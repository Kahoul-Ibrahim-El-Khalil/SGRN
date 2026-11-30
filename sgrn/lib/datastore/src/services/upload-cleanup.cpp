#include <drogon/orm/DbClient.h>
#include <sgrn/datastore/services/upload-cleanup.hpp>

namespace sgrn::datastore::services::upload_cleanup
{

void startUploadCleanupJob() {
    SGRN_INFO("UploadCleanup", "Starting abandoned upload session cleanup job (interval: 1 hour)");
    drogon::app().getLoop()->runInLoop([]() {
        drogon::async_run([]() -> drogon::Task<void> {
            while (true) {
                co_await drogon::sleepCoro(drogon::app().getLoop(), 3600.0); // 1 hour
                try {
                    auto db = drogon::app().getDbClient();
                    if (!db) {
                        SGRN_WARN("UploadCleanup", "No DB client available, skipping purge cycle");
                        continue;
                    }

                    // Delete expired 'active' sessions + their chunks (CASCADE)
                    auto result = co_await db->execSqlCoro("DELETE FROM storage.upload_sessions "
                                                           "WHERE status = 'active' AND expires_at < NOW()");

                    int64_t deleted = result.affectedRows();
                    if (deleted > 0) {
                        SGRN_INFO("UploadCleanup", "Purged {} abandoned upload session(s)", deleted);
                    }

                    // Prune old terminated/expired sessions that are not referenced by files/directories
                    // (storage.files/directories have ON DELETE CASCADE on session_id).
                    auto sess_res =
                        co_await db->execSqlCoro("DELETE FROM core.sessions s "
                                                 "WHERE (s.terminated_at < NOW() - INTERVAL '30 days' "
                                                 "       OR (s.terminated_at IS NULL AND s.expires_at < NOW() - INTERVAL '7 days')) "
                                                 "  AND NOT EXISTS (SELECT 1 FROM storage.files f WHERE f.session_id = s.id) "
                                                 "  AND NOT EXISTS (SELECT 1 FROM storage.directories d WHERE d.session_id = s.id)");
                    if (sess_res.affectedRows() > 0) {
                        SGRN_INFO("UploadCleanup", "Purged {} stale session(s)", sess_res.affectedRows());
                    }

                    // Garbage-collect unreferenced extracted text blobs older than 1 hour.
                    auto blob_res = co_await db->execSqlCoro(
                        "DELETE FROM indexing.content_blobs b "
                        "WHERE b.created_at < NOW() - INTERVAL '1 hour' "
                        "  AND NOT EXISTS (SELECT 1 FROM indexing.content c WHERE c.text_blob_sha512 = b.content_sha512)");
                    if (blob_res.affectedRows() > 0) {
                        SGRN_INFO("UploadCleanup", "Garbage-collected {} unreferenced content blob(s)", blob_res.affectedRows());
                    }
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