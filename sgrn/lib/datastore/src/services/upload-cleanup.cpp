#include <drogon/orm/DbClient.h>
#include <sgrn/datastore/plugins/aws/S3Client.hpp>
#include <sgrn/datastore/services/storage.hpp>
#include <sgrn/datastore/services/upload-cleanup.hpp>
#include <sgrn/utils/env.hpp>

#include <unordered_set>
#include <vector>

namespace sgrn::datastore::services::upload_cleanup
{

namespace
{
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

    // Re-verify before deleting to avoid racing concurrent uploads.
    std::vector<std::string> verified;
    for (const std::string& k : orphans) {
        drogon::orm::Result hit =
            co_await db->execSqlCoro("SELECT 1 FROM storage.objects WHERE bucket = $1 AND key = $2 LIMIT 1", bucket, k);
        if (hit.empty()) {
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

                    // Garbage-collect unreferenced extracted text blobs older than 1 hour.
                    drogon::orm::Result blob_res = co_await db->execSqlCoro(
                        "DELETE FROM indexing.content_blobs b "
                        "WHERE b.created_at < NOW() - INTERVAL '1 hour' "
                        "  AND NOT EXISTS (SELECT 1 FROM indexing.content c WHERE c.text_blob_sha512 = b.content_sha512)");
                    if (blob_res.affectedRows() > 0) {
                        SGRN_INFO("UploadCleanup", "Garbage-collected {} unreferenced content blob(s)", blob_res.affectedRows());
                    }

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