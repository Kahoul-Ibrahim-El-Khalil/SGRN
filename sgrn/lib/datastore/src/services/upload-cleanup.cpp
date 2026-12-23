#include <drogon/orm/DbClient.h>
#include <sgrn/datastore/core/db.hpp>
#include <sgrn/datastore/plugins/aws/S3Client.hpp>
#include <sgrn/datastore/services/storage.hpp>
#include <sgrn/datastore/services/upload-cleanup.hpp>
#include <sgrn/utils/env.hpp>

#include <exception>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sgrn::datastore::services::upload_cleanup
{

namespace
{
using BlobKeysByBucket = std::unordered_map<std::string, std::vector<std::string>>;

// Deletes Garage objects and returns the keys that are really gone. Failures
// are logged, never thrown: callers keep their DB bookkeeping for keys that
// are not in the returned list, and the orphan GC stays as a backstop.
drogon::Task<std::vector<std::string>> deleteGarageObjects(std::string t_bucket, std::vector<std::string> t_keys) {
    using namespace sgrn::datastore::plugins::aws;
    std::vector<std::string> deleted;
    S3Client* s3 = drogon::app().getPlugin<S3Client>();
    if (!s3 || t_keys.empty()) {
        co_return deleted;
    }
    Result<S3DeleteResult, BackendError> del_res = co_await s3->deleteFiles(t_bucket, std::move(t_keys));
    if (del_res.hasError()) {
        SGRN_WARN("UploadCleanup", "Garage delete failed for bucket '{}': {}", t_bucket, del_res.error().message);
        co_return deleted;
    }
    for (const std::string& key : del_res.value().deleted) {
        deleted.push_back(key);
    }
    for (const auto& err : del_res.value().errors) {
        SGRN_WARN("UploadCleanup", "Garage delete error in bucket '{}': {}", t_bucket, err.key);
    }
    co_return deleted;
}

// Garbage-collect unreferenced extracted-text blobs older than 1 hour.
//
// The DELETE hands back each blob's Garage location. trg_cleanup_blob_object
// removes the storage.objects row in the same statement, so the Garage object
// has to be deleted here: afterwards nothing in the DB names it any more, and
// the orphan GC (dry-run unless SGRN_ORPHAN_GC_PURGE is set) would be the only
// thing left that could ever reclaim it. Previously only the content_blobs row
// was deleted, leaking both the objects row and the Garage object forever.
drogon::Task<void> collectGarbageBlobs(drogon::orm::DbClientPtr t_db) {
    drogon::orm::Result res =
        co_await t_db->execSqlCoro("DELETE FROM indexing.content_blobs b USING storage.objects o "
                                   "WHERE o.id = b.object_id "
                                   "  AND b.created_at < NOW() - INTERVAL '1 hour' "
                                   "  AND NOT EXISTS (SELECT 1 FROM indexing.content c WHERE c.text_blob_sha512 = b.content_sha512) "
                                   "RETURNING o.bucket AS bucket, o.key AS key");
    if (res.empty()) {
        co_return;
    }
    BlobKeysByBucket by_bucket;
    for (const drogon::orm::Row& row : res) {
        by_bucket[row["bucket"].as<std::string>()].push_back(row["key"].as<std::string>());
    }
    for (auto& [bucket, keys] : by_bucket) {
        (void)co_await deleteGarageObjects(bucket, std::move(keys));
    }
    SGRN_INFO("UploadCleanup", "Garbage-collected {} unreferenced content blob(s)", res.size());
}

// One-time, self-healing move of legacy extracted-text blobs from
// 'indexing/content/<sha512>' to the bare '<sha512>' key. Order is copy ->
// repoint the DB row -> delete the old object, so a crash at any step leaves
// the blob readable and the next cycle simply retries.
drogon::Task<void> migrateLegacyBlobKeys(drogon::orm::DbClientPtr t_db) {
    using namespace sgrn::datastore::plugins::aws;
    S3Client* s3 = drogon::app().getPlugin<S3Client>();
    if (!s3) {
        co_return;
    }
    drogon::orm::Result rows = co_await t_db->execSqlCoro("SELECT o.id AS id, o.bucket AS bucket, o.key AS old_key, "
                                                          "       b.content_sha512 AS new_key "
                                                          "FROM indexing.content_blobs b "
                                                          "JOIN storage.objects o ON o.id = b.object_id "
                                                          "WHERE o.key <> b.content_sha512 "
                                                          "ORDER BY o.id LIMIT 200");
    int64_t moved = 0;
    for (const drogon::orm::Row& row : rows) {
        const int64_t id = row["id"].as<int64_t>();
        const std::string bucket = row["bucket"].as<std::string>();
        const std::string old_key = row["old_key"].as<std::string>();
        const std::string new_key = row["new_key"].as<std::string>();
        // One bad row must not stall the rest: failures are logged and retried next cycle.
        try {
            Result<void, BackendError> copy_res = co_await s3->copyFile(bucket, old_key, bucket, new_key);
            if (copy_res.hasError()) {
                SGRN_WARN("UploadCleanup", "Blob key migration: copy '{}' failed: {}", old_key, copy_res.error().message);
                continue;
            }
            drogon::orm::Result upd =
                co_await t_db->execSqlCoro("UPDATE storage.objects SET key = $2 WHERE id = $1 AND key = $3", id, new_key, old_key);
            if (upd.affectedRows() == 0) {
                continue; // changed concurrently; the next cycle re-evaluates it
            }
            (void)co_await s3->deleteFile(bucket, old_key);
            ++moved;
        } catch (const std::exception& e) {
            SGRN_WARN("UploadCleanup", "Blob key migration failed for object {}: {}", id, e.what());
        }
    }
    if (moved > 0) {
        SGRN_INFO("UploadCleanup", "Migrated {} extracted-text blob(s) to hash-only keys", moved);
    }
    co_return;
}

// Reclaims extracted-text objects that the old blob GC leaked: legacy-keyed
// storage.objects rows that no content_blobs row points at any more. The
// Garage object is deleted first; the row only goes once Garage confirms.
drogon::Task<void> reapLeakedBlobObjects(drogon::orm::DbClientPtr t_db) {
    drogon::orm::Result rows =
        co_await t_db->execSqlCoro("SELECT o.id AS id, o.bucket AS bucket, o.key AS key "
                                   "FROM storage.objects o "
                                   "WHERE o.key LIKE 'indexing/content/%' "
                                   "  AND NOT EXISTS (SELECT 1 FROM indexing.content_blobs b WHERE b.object_id = o.id) "
                                   "ORDER BY o.id LIMIT 200");
    if (rows.empty()) {
        co_return;
    }
    BlobKeysByBucket by_bucket;
    std::unordered_map<std::string, int64_t> id_by_key; // keys are unique per bucket; bucket is prefixed below
    for (const drogon::orm::Row& row : rows) {
        const std::string bucket = row["bucket"].as<std::string>();
        const std::string key = row["key"].as<std::string>();
        by_bucket[bucket].push_back(key);
        id_by_key[bucket + '\n' + key] = row["id"].as<int64_t>();
    }
    int64_t reclaimed = 0;
    for (auto& [bucket, keys] : by_bucket) {
        const std::vector<std::string> gone = co_await deleteGarageObjects(bucket, std::move(keys));
        for (const std::string& key : gone) {
            const int64_t id = id_by_key[bucket + '\n' + key];
            co_await t_db->execSqlCoro("SELECT storage.delete_object_if_unreferenced($1)", id);
            ++reclaimed;
        }
    }
    if (reclaimed > 0) {
        SGRN_INFO("UploadCleanup", "Reclaimed {} leaked extracted-text object(s)", reclaimed);
    }
    co_return;
}

// Blob housekeeping that must never break the rest of the purge cycle (for
// example while migration 014 has not been applied yet).
drogon::Task<void> runBlobMaintenance(drogon::orm::DbClientPtr t_db) {
    try {
        co_await migrateLegacyBlobKeys(t_db);
        co_await reapLeakedBlobObjects(t_db);
        // Keep the index-cost model (modeled GIN weight per byte of text)
        // aligned with the real index footprint.
        co_await t_db->execSqlCoro("SELECT indexing.refresh_cost_model()");
    } catch (const std::exception& e) {
        SGRN_WARN("UploadCleanup", "Blob maintenance skipped: {}", e.what());
    }
}

drogon::Task<void> runScheduledOrphanGc(const drogon::orm::DbClientPtr& db) {
    using namespace sgrn::datastore::plugins::aws;
    S3Client* s3 = drogon::app().getPlugin<S3Client>();
    if (!s3) {
        co_return;
    }
    const std::string bucket = services::storage::currentStorageConfig().default_bucket;
    if (bucket.empty()) {
        co_return;
    }

    const bool purge_enabled = sgrn::utils::env::getBool("SGRN_ORPHAN_GC_PURGE", false);

    std::string token;
    std::vector<std::string> candidates;
    constexpr uint32_t kMaxPages = 10;
    for (uint32_t page = 0; page < kMaxPages; ++page) {
        Result<S3ListObjectsResult, BackendError> list_res = co_await s3->listObjects(bucket, "", token, 1000);
        if (list_res.hasError()) {
            SGRN_WARN("OrphanGC", "S3 listObjects failed for bucket '{}': {}", bucket, list_res.error().message);
            co_return;
        }
        const S3ListObjectsResult& batch = list_res.value();
        for (const S3ObjectSummary& obj : batch.objects) {
            // Skip reserved indexing/OCR prefixes
            if (obj.key.rfind("index/", 0) == 0 || obj.key.rfind("ocr/", 0) == 0) {
                continue;
            }
            candidates.push_back(obj.key);
        }
        if (!batch.is_truncated || batch.next_continuation_token.empty()) {
            break;
        }
        token = batch.next_continuation_token;
    }

    if (candidates.empty()) {
        co_return;
    }

    drogon::orm::Result db_rows = co_await db->execSqlCoro("SELECT key FROM storage.objects WHERE bucket = $1", bucket);
    std::unordered_set<std::string> db_keys;
    db_keys.reserve(db_rows.size() * 2 + 16);
    for (const drogon::orm::Row& row : db_rows) {
        db_keys.insert(row["key"].as<std::string>());
    }

    std::vector<std::string> orphans;
    for (const std::string& k : candidates) {
        if (db_keys.find(k) == db_keys.end()) {
            orphans.push_back(k);
        }
    }

    if (orphans.empty()) {
        co_return;
    }

    if (!purge_enabled) {
        SGRN_INFO("OrphanGC", "Dry-run scan found {} orphaned object(s) in bucket '{}' (set SGRN_ORPHAN_GC_PURGE=1 to auto-purge)",
            orphans.size(), bucket);
        co_return;
    }

    // Re-verify before deleting to avoid racing concurrent uploads. One
    // ANY() query replaces the previous one-SELECT-per-key loop.
    std::vector<std::string> verified;
    verified.reserve(orphans.size());
    {
        drogon::orm::Result hits = co_await sgrn::datastore::core::execSqlCoroVec(db,
            "SELECT key FROM storage.objects WHERE bucket = $1 AND key = ANY($2::text[])",
            {bucket, sgrn::datastore::core::pgTextArray(orphans)});
        std::unordered_set<std::string> referenced;
        referenced.reserve(hits.size() * 2 + 16);
        for (const drogon::orm::Row& row : hits)
            referenced.insert(row["key"].as<std::string>());
        for (const std::string& k : orphans) {
            if (referenced.find(k) == referenced.end())
                verified.push_back(k);
        }
    }
    if (!verified.empty()) {
        Result<S3DeleteResult, BackendError> del_res = co_await s3->deleteFiles(bucket, verified);
        if (del_res.hasError()) {
            SGRN_WARN("OrphanGC", "Scheduled purge failed for bucket '{}': {}", bucket, del_res.error().message);
        } else {
            SGRN_INFO("OrphanGC", "Scheduled purge deleted {} orphaned object(s) from bucket '{}'", del_res.value().deleted.size(), bucket);
        }
    }
    co_return;
}
} // namespace

void startUploadCleanupJob() {
    SGRN_INFO("UploadCleanup", "Starting abandoned upload session cleanup job (interval: 1 hour)");
    drogon::app().getLoop()->runInLoop([]() {
        drogon::async_run([]() -> drogon::Task<void> {
            while (true) {
                co_await drogon::sleepCoro(drogon::app().getLoop(), 3600.0); // 1 hour
                try {
                    drogon::orm::DbClientPtr db = drogon::app().getDbClient();
                    if (!db) {
                        SGRN_WARN("UploadCleanup", "No DB client available, skipping purge cycle");
                        continue;
                    }

                    // Delete expired 'active' sessions + their chunks (CASCADE)
                    drogon::orm::Result result = co_await db->execSqlCoro("DELETE FROM storage.upload_sessions "
                                                                          "WHERE status = 'active' AND expires_at < NOW()");

                    int64_t deleted = result.affectedRows();
                    if (deleted > 0) {
                        SGRN_INFO("UploadCleanup", "Purged {} abandoned upload session(s)", deleted);
                    }

                    // Prune old terminated/expired sessions that are not referenced by files/directories
                    // (storage.files/directories have ON DELETE CASCADE on session_id).
                    drogon::orm::Result sess_res =
                        co_await db->execSqlCoro("DELETE FROM core.sessions s "
                                                 "WHERE (s.terminated_at < NOW() - INTERVAL '30 days' "
                                                 "       OR (s.terminated_at IS NULL AND s.expires_at < NOW() - INTERVAL '7 days')) "
                                                 "  AND NOT EXISTS (SELECT 1 FROM storage.files f WHERE f.session_id = s.id) "
                                                 "  AND NOT EXISTS (SELECT 1 FROM storage.directories d WHERE d.session_id = s.id)");
                    if (sess_res.affectedRows() > 0) {
                        SGRN_INFO("UploadCleanup", "Purged {} stale session(s)", sess_res.affectedRows());
                    }

                    // Garbage-collect unreferenced extracted text blobs (DB row,
                    // object row and Garage object), then migrate/reclaim legacy ones.
                    co_await collectGarbageBlobs(db);
                    co_await runBlobMaintenance(db);

                    co_await runScheduledOrphanGc(db);
                } catch (const std::exception& e) {
                    SGRN_ERROR("UploadCleanup", "Purge cycle failed: {}", e.what());
                } catch (...) {
                    SGRN_ERROR("UploadCleanup", "Purge cycle failed with unknown exception");
                }
            }
        });
    });
}

} // namespace sgrn::datastore::services::upload_cleanup