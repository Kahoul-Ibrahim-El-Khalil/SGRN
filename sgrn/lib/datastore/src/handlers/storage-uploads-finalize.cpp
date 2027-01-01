#include <drogon/orm/Exception.h>
#include <fmt/core.h>
#include <sgrn/datastore/core/db.hpp>
#include <sgrn/datastore/core/orm-glaze.hpp>
#include <sgrn/datastore/crypto/key-store.hpp>
#include <sgrn/datastore/error/ApiErrors.hpp>
#include <sgrn/datastore/filters/types.hpp>
#include <sgrn/datastore/handlers/storage.hpp>
#include <sgrn/datastore/services/storage.hpp>
#include <sgrn/datastore/utils/helpers.hpp>
#include <sgrn/datastore/utils/respond.hpp>
#include <sgrn/datastore/utils/safe-access.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/utils/crypto/stream.hpp>
#include <sgrn/utils/encoding.hpp>
#include <sgrn/utils/file-signature.hpp>
#include <sgrn/utils/hashing.hpp>
#include <sgrn/utils/mime.hpp>
#include <sgrn/utils/parse.hpp>
#include <sgrn/utils/strings.hpp>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <fstream>
#include <json/value.h>
#include <map>
#include <mutex>
#include <openssl/evp.h>
#include <unordered_map>
#include <unordered_set>

#ifdef DEBUG_STORAGE_HANDLER
#define DEBUG_LOG(...) SGRN_DEBUG("StorageHandler", __VA_ARGS__)
#define INFO_LOG(...) SGRN_INFO("StorageHandler", __VA_ARGS__)
#define WARN_LOG(...) SGRN_WARN("StorageHandler", __VA_ARGS__)
#define ERROR_LOG(...) SGRN_ERROR("StorageHandler", __VA_ARGS__)
#else
#define DEBUG_LOG(...) ((void)0)
#define INFO_LOG(...) ((void)0)
#define WARN_LOG(...) ((void)0)
#define ERROR_LOG(...) ((void)0)
#endif

#include "debug-http-request.hpp"
#include "debug-pretty-json.hpp"
#include "storage-shared.hpp"
#include "storage-uploads-internal.hpp"

namespace sgrn::datastore::handlers::storage
{
using namespace drogon;

using sgrn::datastore::services::storage::ScopeContext;
using sgrn::datastore::services::storage::StorageScope;

using namespace detail;

static Task<void> rollbackEncryptedUpload(sgrn::datastore::plugins::aws::S3Client* s3, const drogon::orm::DbClientPtr& db,
    const std::string& bucket, const std::string& obj_key, const std::string& key_id, int64_t object_id, std::optional<int64_t> file_id) {
    if (sgrn::datastore::crypto::SqliteKeyProvider* ks = sgrn::datastore::crypto::getKeyStore())
        (void)ks->shred(key_id);
    if (file_id)
        co_await db->execSqlCoro("DELETE FROM storage.files WHERE id = $1", *file_id);
    co_await s3->deleteFile(bucket, obj_key);
    co_await db->execSqlCoro("DELETE FROM storage.objects WHERE id = $1", object_id);
}

namespace
{

constexpr char kSegmentQuery[] = "SELECT uc.object_id, o.key "
                                 "FROM storage.upload_chunks uc "
                                 "JOIN storage.objects o ON o.id = uc.object_id "
                                 "WHERE uc.upload_id = $1 AND uc.object_id IS NOT NULL";

/// Parses the "pending/<upload_id>/<seg_idx>" object rows into seg_idx -> object_id.
/// nullopt if any key is malformed: dropping a segment would truncate the file.
std::optional<std::map<int32_t, int64_t>> parseExistingSegments(const drogon::orm::Result& t_seg_rows) {
    std::map<int32_t, int64_t> existing_segs;
    for (const ExistingSegmentRow& row : sgrn::orm::fromResult<ExistingSegmentRow, kSegmentQuery>(t_seg_rows)) {
        const size_t slash = row.key.rfind('/');
        if (slash == std::string::npos)
            return std::nullopt;
        const std::optional<int32_t> idx = sgrn::utils::parseInt<int32_t>(std::string_view(row.key).substr(slash + 1));
        if (!idx)
            return std::nullopt;
        existing_segs.emplace(*idx, row.object_id);
    }
    return existing_segs;
}

/// Only one request at a time may finalize a given upload (per process).
class CompletionClaim {
public:
    explicit CompletionClaim(std::string t_id)
        : id_(std::move(t_id)) {
        const std::lock_guard<std::mutex> lock(mutex_);
        owned_ = active_.insert(id_).second;
    }
    ~CompletionClaim() {
        if (!owned_)
            return;
        const std::lock_guard<std::mutex> lock(mutex_);
        active_.erase(id_);
    }
    CompletionClaim(const CompletionClaim&) = delete;
    CompletionClaim& operator=(const CompletionClaim&) = delete;
    bool owned() const {
        return owned_;
    }

private:
    static inline std::mutex mutex_;
    static inline std::unordered_set<std::string> active_;
    std::string id_;
    bool owned_{false};
};

/// Ends the zstd stream into state.seg_buf. Returns an error message on failure.
template <typename State>
std::optional<std::string> endCompressionStream(State& t_state) {
    if (!t_state.server_compressed || !t_state.cstream)
        return std::nullopt;
    std::vector<char> out_buf(ZSTD_CStreamOutSize());
    size_t remaining = 0;
    do {
        ZSTD_outBuffer zstd_out{out_buf.data(), out_buf.size(), 0};
        remaining = ZSTD_endStream(t_state.cstream, &zstd_out);
        if (ZSTD_isError(remaining))
            return fmt::format("Compression flush error: {}", ZSTD_getErrorName(remaining));
        t_state.seg_buf.insert(t_state.seg_buf.end(), out_buf.data(), out_buf.data() + zstd_out.pos);
    } while (remaining != 0);
    return std::nullopt;
}

std::string toLower(std::string t_text) {
    std::transform(t_text.begin(), t_text.end(), t_text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return t_text;
}

/// Message when the first bytes clearly belong to another known format than the declared one.
Task<std::optional<std::string>> findContentMismatch(drogon::orm::DbClientPtr db, sgrn::datastore::plugins::aws::S3Client* s3,
    std::string bucket, std::string upload_id, std::string declared_ext) {
    Result<sgrn::datastore::plugins::aws::S3Response, BackendError> content_res =
        co_await s3->getObjectResponse(bucket, "pending/" + upload_id + "/0", 4096);
    if (!content_res.has_value())
        co_return std::nullopt;
    const std::string_view preview = std::string_view(content_res->body).substr(0, 4096);
    const std::optional<std::string> sniffed = sgrn::utils::file_signature::sniffExtension(preview);
    if (!sniffed || sniffed->empty())
        co_return std::nullopt;

    const std::string declared_lower = toLower(std::move(declared_ext));
    const std::string sniffed_lower = toLower(*sniffed);
    if (sgrn::utils::file_signature::isCompatibleSniffedFormat(declared_lower, sniffed_lower))
        co_return std::nullopt;
    if (!(co_await services::storage::helpers::getFormat(db, sniffed_lower)).has_value())
        co_return std::nullopt;
    co_return fmt::format("Content type mismatch: file content appears to be '{}' but was declared as '{}'", sniffed_lower, declared_lower);
}

using Segments = std::vector<std::pair<int32_t, int64_t>>;

/// Moves "pending/" segments to their content-addressed keys, reusing objects that already exist.
Task<Result<Segments, std::string>> promoteSegments(sgrn::datastore::plugins::aws::S3Client* s3, drogon::orm::DbClientPtr db,
    std::string bucket, std::string upload_id, std::string file_hash, std::map<int32_t, int64_t> existing_segs) {
    Segments segments;
    // Resolve every dedup candidate in one round-trip: final keys are
    // deterministic ("uploads/<hash>/<part>"), so the old per-part
    // SELECT is unnecessary.
    std::vector<std::string> final_keys;
    final_keys.reserve(existing_segs.size());
    for (size_t i = 0; i < existing_segs.size(); ++i)
        final_keys.push_back("uploads/" + file_hash + "/" + std::to_string(i));

    std::unordered_map<std::string, int64_t> dedup_by_key;
    if (!final_keys.empty()) {
        drogon::orm::Result dedup_rows = co_await sgrn::datastore::core::execSqlCoroVec(db,
            "SELECT id, key FROM storage.objects WHERE bucket = $1 AND key = ANY($2::text[])",
            {bucket, sgrn::datastore::core::pgTextArray(final_keys)});
        dedup_by_key.reserve(dedup_rows.size() * 2 + 16);
        for (const drogon::orm::Row& row : dedup_rows)
            dedup_by_key.emplace(row["key"].as<std::string>(), row["id"].as<int64_t>());
    }

    // Defer S3 deletes / row deletes / hash stamping until the whole
    // part loop has succeeded; each is then a single batched call.
    std::vector<std::string> prov_keys_to_delete;
    std::vector<int64_t> old_ids_to_delete;
    std::vector<int64_t> final_ids_to_stamp;
    prov_keys_to_delete.reserve(existing_segs.size());
    old_ids_to_delete.reserve(existing_segs.size());
    final_ids_to_stamp.reserve(existing_segs.size());

    int32_t part_idx = 0;
    for (const auto& [old_seg_idx, old_obj_id] : existing_segs) {
        const std::string prov_key = "pending/" + upload_id + "/" + std::to_string(old_seg_idx);
        // final_keys has one entry per existing_segs element; part_idx increments once per iteration.
        // cppcheck-suppress containerOutOfBounds
        const std::string& final_key = final_keys[static_cast<size_t>(part_idx)];

        int64_t final_obj_id = 0;
        auto dedup_it = dedup_by_key.find(final_key);
        if (dedup_it != dedup_by_key.end()) {
            final_obj_id = dedup_it->second;
            prov_keys_to_delete.push_back(prov_key);
            old_ids_to_delete.push_back(old_obj_id);
        } else {
            Result<void, BackendError> copy_res = co_await s3->copyFile(bucket, prov_key, bucket, final_key);
            if (copy_res.hasError())
                co_return Error(fmt::format("Failed to rename segment {}: {}", part_idx, copy_res.error().message));
            prov_keys_to_delete.push_back(prov_key);
            co_await db->execSqlCoro("UPDATE storage.objects SET key = $1 WHERE id = $2", final_key, old_obj_id);
            final_obj_id = old_obj_id;
        }
        final_ids_to_stamp.push_back(final_obj_id);
        segments.emplace_back(part_idx, final_obj_id);
        ++part_idx;
    }

    if (!prov_keys_to_delete.empty())
        (void)co_await s3->deleteFiles(bucket, std::move(prov_keys_to_delete));
    if (!old_ids_to_delete.empty())
        co_await sgrn::datastore::core::execSqlCoroVec(
            db, "DELETE FROM storage.objects WHERE id = ANY($1::bigint[])", {sgrn::datastore::core::pgBigintArray(old_ids_to_delete)});
    if (!final_ids_to_stamp.empty())
        co_await sgrn::datastore::core::execSqlCoroVec(db, "UPDATE storage.objects SET sha512 = $1 WHERE id = ANY($2::bigint[])",
            {file_hash, sgrn::datastore::core::pgBigintArray(final_ids_to_stamp)});
    co_return segments;
}

/// Joins the session's target directory and filename into the virtual path.
std::string buildVirtualFilePath(const std::string& t_target_path, const std::string& t_filename) {
    if (t_target_path.empty() || t_target_path == "/")
        return "/" + t_filename;
    std::string path = t_target_path;
    if (path.back() != '/')
        path += '/';
    path += t_filename;
    return path;
}

} // namespace

Task<HttpResponsePtr> StorageApiHandler::handleCompleteUploadSession(HttpRequestPtr tsp_req) {
    DEBUG_HTTP_REQUEST(tsp_req, "handleCompleteUploadSession");
    const std::string upload_id = uploadIdFromRequest(tsp_req, UploadIdSource::JsonBody);

    CO_RETURN_IF(upload_id.empty(), createTypedResponse(BackendErrorResponse{"upload_id is required", k400BadRequest}));

    const CompletionClaim claim(upload_id);
    CO_RETURN_IF(!claim.owned(), createTypedResponse(BackendErrorResponse{"Upload is already being completed", k409Conflict}));

    try {
        Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
        CO_RETURN_IF(db_res.hasError(), createTypedResponse(BackendErrorResponse{db_res.error()}));
        drogon::orm::DbClientPtr db = db_res.value();

        // -- 1. Load and validate session
        drogon::orm::Result s_rows = co_await db->execSqlCoro(kUploadCompletionQuery, upload_id);
        if (s_rows.empty())
            co_return createTypedResponse(BackendErrorResponse{"Upload session not found", k404NotFound});

        const UploadSessionCompletionRow s = sgrn::orm::fromRow<UploadSessionCompletionRow, kUploadCompletionQuery>(s_rows[0]);
        const SessionActor actor = sessionActor(tsp_req);
        const bool is_uploader = (s.user_id && actor.user_id && *s.user_id == *actor.user_id) ||
                                 (s.automated_service_id && actor.service_id && *s.automated_service_id == *actor.service_id);

        CO_RETURN_IF(!is_uploader, createTypedResponse(BackendErrorResponse{"Upload session not found", k404NotFound}));

        CO_RETURN_IF(s.status != "active", createTypedResponse(BackendErrorResponse{"Upload session is not active", k409Conflict}));

        CO_RETURN_IF(s.expired, createTypedResponse(BackendErrorResponse{"Upload session expired", k410Gone}));

        const int32_t total_chunks = s.total_chunks;

        CO_RETURN_IF(s.uploaded_chunks_count < total_chunks,
            createTypedResponse(BackendErrorResponse{"Cannot complete: not all chunks have been uploaded", k400BadRequest}));

        const std::string& filename = s.filename;
        const std::string& target_path = s.target_path;
        const int64_t declared_size = s.total_size;
        const std::string mime_type = s.mime_type.value_or("application/octet-stream");
        const bool is_encrypted = s.is_encrypted;
        const std::string domain_str = s.domain.value_or("");
        const std::string& scope_name = s.scope;

        // Owner of the resulting file (resolved at init, never re-derived from the path)
        std::optional<int32_t> owner_user = s.owner_user_id;
        std::optional<int32_t> owner_service = s.owner_service_id;
        if (!owner_user && !owner_service) { // fallback: uploader
            owner_user = s.user_id;
            owner_service = s.automated_service_id;
        }

        int64_t owner_session = 0;
        if (tsp_req->attributes()->find("auth_context")) {
            owner_session = tsp_req->attributes()->get<filters::AuthContext>("auth_context").session_id;
        } else if (tsp_req->attributes()->find("session_claims")) {
            owner_session = tsp_req->attributes()->get<::sgrn::datastore::auth::SessionClaims>("session_claims").session_id;
        }
        if ((scope_name == "users" || scope_name == "automated_services") && s.owner_session_id && *s.owner_session_id > 0) {
            owner_session = *s.owner_session_id;
        }

        // -- 2. Recover streaming pipeline state
        std::shared_ptr<UploadSessionState> state = getOrCreateUploadState(upload_id, mime_type, kCompressionLevel);

        CO_RETURN_IF(!state, createTypedResponse(BackendErrorResponse{"Failed to recover upload stream state", k500InternalServerError}));

        Result<sgrn::datastore::plugins::aws::S3Client*, BackendError> s3_res = storage_service_.S3Client();

        CO_RETURN_IF(s3_res.hasError(),
            createTypedResponse(BackendErrorResponse{fmt::format("S3 unavailable: {}", s3_res.error().message), k500InternalServerError}));
        sgrn::datastore::plugins::aws::S3Client* s3 = s3_res.value();
        const services::storage::StorageConfig live_cfg = services::storage::currentStorageConfig();
        const std::string bucket = live_cfg.default_bucket;

        // -- 3. Collect already-flushed segments from DB
        drogon::orm::Result seg_rows = co_await db->execSqlCoro(kSegmentQuery, upload_id);
        std::optional<std::map<int32_t, int64_t>> parsed_segs = parseExistingSegments(seg_rows);
        CO_RETURN_IF(!parsed_segs, createTypedResponse(BackendErrorResponse{"Corrupt upload segment key", k500InternalServerError}));
        std::map<int32_t, int64_t> existing_segs = std::move(*parsed_segs);

        // -- 4. Flush remaining compressed bytes (zstd endStream)
        if (const std::optional<std::string> flush_error = endCompressionStream(*state)) {
            removeUploadState(upload_id);
            co_return createTypedResponse(BackendErrorResponse{*flush_error, k500InternalServerError});
        }

        if (!state->seg_buf.empty()) {
            int32_t seg_idx = state->next_seg_idx++;
            Result<int64_t, BackendError> flush_res =
                co_await flushSegment(s3, db, bucket, upload_id, seg_idx, state->seg_buf, mime_type, state->server_compressed);
            if (flush_res.hasError()) {
                removeUploadState(upload_id);
                co_return createTypedResponse(BackendErrorResponse{
                    fmt::format("Failed to store final segment: {}", flush_res.error().message), k500InternalServerError});
            }
            existing_segs.emplace(seg_idx, flush_res.value());
            state->seg_buf.clear();
        }

        if (existing_segs.empty()) {
            removeUploadState(upload_id);
            co_return createTypedResponse(BackendErrorResponse{"No segments produced", k500InternalServerError});
        }

        // -- 5. Finalize SHA-512 hash over original bytes
        std::array<unsigned char, EVP_MAX_MD_SIZE> hash_bytes{};
        unsigned int hash_len = 0;
        if (EVP_DigestFinal_ex(state->hash_ctx, hash_bytes.data(), &hash_len) != 1) {
            removeUploadState(upload_id);
            co_return createTypedResponse(BackendErrorResponse{"Failed to finalize file hash", k500InternalServerError});
        }
        std::string file_hash = sgrn::utils::encoding::toBase64Url(hash_bytes.data(), hash_len);
        const int64_t original_bytes = state->original_bytes;
        const bool server_compressed = state->server_compressed;
        removeUploadState(upload_id);

        // Integrity: a retried/duplicated chunk or a lost stream state shows up here.
        if (original_bytes != declared_size) {
            co_await db->execSqlCoro("UPDATE storage.upload_sessions SET status = 'aborted', updated_at = NOW() WHERE id = $1", upload_id);
            co_return createTypedResponse(BackendErrorResponse{
                fmt::format("Size mismatch: received {} bytes, declared {}", original_bytes, declared_size), k422UnprocessableEntity});
        }

        std::string ext(sgrn::utils::strings::extractExtension(filename));

        // -- 5b. Content sniffing (skipped when the server compressed the payload)
        if (!server_compressed) {
            const std::optional<std::string> mismatch = co_await findContentMismatch(db, s3, bucket, upload_id, ext);
            CO_RETURN_IF(mismatch.has_value(), createTypedResponse(BackendErrorResponse{*mismatch, k422UnprocessableEntity}));
        }

        // -- 6. Prepare final objects (encrypt if policy requested, else dedup & rename)
        std::vector<std::pair<int32_t, int64_t>> final_segments;
        std::string final_key_id;
        std::string final_obj_key;

        if (is_encrypted) {
            sgrn::datastore::crypto::SqliteKeyProvider* key_store = sgrn::datastore::crypto::getKeyStore();
            if (!key_store)
                co_return createTypedResponse(BackendErrorResponse{"Key store is not initialized", k500InternalServerError});

            // Ciphertext must NEVER share the content-addressed "uploads/<hash>/" namespace.
            final_obj_key = "enc/" + upload_id + "/0";

            // co_return above guarantees key_store is non-null; cppcheck does not model co_return control flow.
            // cppcheck-suppress nullPointerRedundantCheck
            Result<sgrn::utils::crypto::KeyRecord> pending_res = key_store->createPending(final_obj_key);
            CO_RETURN_IF(pending_res.hasError(),
                createTypedResponse(BackendErrorResponse{"Failed to create key record: " + pending_res.error(), k500InternalServerError}));
            sgrn::utils::crypto::KeyRecord key_rec = std::move(pending_res.value());
            final_key_id = key_rec.key_id;

            co_await db->execSqlCoro("UPDATE storage.upload_sessions SET pending_key_id = $1 WHERE id = $2", final_key_id, upload_id);

            std::string payload_to_encrypt;
            for (const auto& [old_seg_idx, old_obj_id] : existing_segs) {
                std::string prov_key = "pending/" + upload_id + "/" + std::to_string(old_seg_idx);
                Result<std::string, BackendError> get_res = co_await s3->getObjectContent(bucket, prov_key);
                if (get_res.hasError()) {
                    (void)key_store->shred(final_key_id);
                    co_return createTypedResponse(BackendErrorResponse{"Failed to read segment for encryption", k500InternalServerError});
                }
                payload_to_encrypt.append(*get_res);
            }

            std::span<const uint8_t> plain_span(reinterpret_cast<const uint8_t*>(payload_to_encrypt.data()), payload_to_encrypt.size());
            Result<std::vector<uint8_t>> enc_res =
                sgrn::utils::crypto::encryptBuffer(plain_span, key_rec.dek, final_key_id, key_rec.chunk_size);
            if (enc_res.hasError()) {
                (void)key_store->shred(final_key_id);
                co_return createTypedResponse(BackendErrorResponse{"Encryption failed: " + enc_res.error(), k500InternalServerError});
            }
            const std::vector<uint8_t>& ciphertext = enc_res.value();

            Result<void, BackendError> put_res = co_await s3->uploadFromMemory(bucket, final_obj_key,
                std::string(reinterpret_cast<const char*>(ciphertext.data()), ciphertext.size()), "application/octet-stream");
            if (put_res.hasError()) {
                (void)key_store->shred(final_key_id);
                co_return createTypedResponse(BackendErrorResponse{"Failed to upload ciphertext to storage", k500InternalServerError});
            }

            if (!existing_segs.empty()) {
                std::vector<std::string> prov_keys;
                std::vector<int64_t> old_ids;
                prov_keys.reserve(existing_segs.size());
                old_ids.reserve(existing_segs.size());
                for (const auto& [old_seg_idx, old_obj_id] : existing_segs) {
                    prov_keys.push_back("pending/" + upload_id + "/" + std::to_string(old_seg_idx));
                    old_ids.push_back(old_obj_id);
                }
                (void)co_await s3->deleteFiles(bucket, std::move(prov_keys));
                co_await sgrn::datastore::core::execSqlCoroVec(
                    db, "DELETE FROM storage.objects WHERE id = ANY($1::bigint[])", {sgrn::datastore::core::pgBigintArray(old_ids)});
            }

            std::string ct_sha;
            Result<std::string> sha_res =
                sgrn::utils::computeSha512Data(std::string_view(reinterpret_cast<const char*>(ciphertext.data()), ciphertext.size()),
                    sgrn::utils::HashEncoding::base64url);
            if (sha_res.hasValue()) {
                ct_sha = sha_res.value();
            }
            // Record the zstd layer so the read path knows to decompress after decrypting.
            std::optional<std::string> comp_alg = server_compressed ? std::optional<std::string>("zstd") : std::nullopt;
            std::optional<int32_t> comp_lvl = server_compressed ? std::optional<int32_t>(kCompressionLevel) : std::nullopt;
            drogon::orm::Result obj_res = co_await db->execSqlCoro(
                "INSERT INTO storage.objects (bucket, key, size, original_size, sha512, is_compressed, compression_algorithm, "
                "compression_level, upload_mode) VALUES ($1, $2, $3, $4, $5, $6, $7, $8, 'single') RETURNING id",
                bucket, final_obj_key, static_cast<int64_t>(ciphertext.size()), original_bytes, ct_sha, server_compressed, comp_alg,
                comp_lvl);
            final_segments.emplace_back(0, sgrn::orm::fromRowByName<ObjectIdRow>(obj_res[0]).id);
        } else {
            Result<Segments, std::string> moved = co_await promoteSegments(s3, db, bucket, upload_id, file_hash, existing_segs);
            CO_RETURN_IF(moved.hasError(), createTypedResponse(BackendErrorResponse{moved.error(), k500InternalServerError}));
            final_segments = std::move(moved.value());
        }

        // -- 7. Write DB records (only after all S3 operations confirmed)
        const std::string virtual_file_path = buildVirtualFilePath(target_path, filename);

        // Resolve organisation from session claims for domain scoping
        std::string owner_org;
        {
            const auto& claims = tsp_req->attributes()->get<::sgrn::datastore::auth::SessionClaims>("session_claims");
            owner_org = claims.user.organisation;
        }

        Result<std::optional<int64_t>, BackendError> dir_res = co_await services::storage::helpers::resolveDirectoryPath(
            db, owner_user, owner_service, owner_session, virtual_file_path, domain_str);
        std::optional<int64_t> directory_id = (dir_res.hasValue() && dir_res.value().has_value()) ? dir_res.value() : std::nullopt;

        Result<int64_t, BackendError> file_res =
            co_await services::storage::helpers::insertFile(db, filename, final_segments[0].second, owner_user, owner_service,
                owner_session, ext, directory_id, domain_str, is_encrypted ? std::optional<std::string>(final_key_id) : std::nullopt,
                is_encrypted, services::storage::currentStorageConfig().versioning_enabled, owner_org);
        if (file_res.hasError()) {
            if (is_encrypted)
                co_await rollbackEncryptedUpload(s3, db, bucket, final_obj_key, final_key_id, final_segments[0].second, std::nullopt);
            const BackendError& err = file_res.error();
            if (err.kind == BackendErrorKind::AlreadyExists)
                co_return createTypedResponse(BackendErrorResponse{"A file with that name already exists in this location.", k409Conflict});
            co_return createTypedResponse(BackendErrorResponse{err.message, k500InternalServerError});
        }
        const int64_t file_id = file_res.value();

        if (is_encrypted) {
            sgrn::datastore::crypto::SqliteKeyProvider* ks = sgrn::datastore::crypto::getKeyStore();
            if (!ks) {
                co_await rollbackEncryptedUpload(s3, db, bucket, final_obj_key, final_key_id, final_segments[0].second, file_id);
                co_return createTypedResponse(BackendErrorResponse{"Key store is not initialized", k500InternalServerError});
            }
            // co_return above guarantees ks is non-null; cppcheck does not model co_return control flow.
            // cppcheck-suppress nullPointerRedundantCheck
            Result<void> act_res = ks->activate(final_key_id, std::to_string(file_id));
            if (act_res.hasError()) {
                // A file whose key never activates is undecryptable: do not leave it behind.
                SGRN_ERROR("StorageUpload", "Key activation failed for key {}: {}", final_key_id, act_res.error());
                co_await rollbackEncryptedUpload(s3, db, bucket, final_obj_key, final_key_id, final_segments[0].second, file_id);
                co_return createTypedResponse(
                    BackendErrorResponse{fmt::format("Failed to activate encryption key: {}", act_res.error()), k500InternalServerError});
            }
        }

        const std::string seg_role = (final_segments.size() == 1) ? "primary" : "part";
        for (const auto& [pidx, obj_id] : final_segments) {
            co_await db->execSqlCoro("INSERT INTO storage.file_objects (file_id, object_id, part_index, role) "
                                     "VALUES ($1, $2, $3, $4) ON CONFLICT (file_id, part_index) DO UPDATE SET object_id = "
                                     "EXCLUDED.object_id, role = EXCLUDED.role",
                file_id, obj_id, pidx, seg_role);
        }

        const services::storage::StorageConfig version_cfg = services::storage::currentStorageConfig();
        if (version_cfg.versioning_enabled) {
            Result<void, BackendError> version_res = co_await services::storage::commitFileVersion(db, file_id, file_hash, original_bytes,
                is_encrypted, is_encrypted ? std::optional<std::string>(final_key_id) : std::nullopt, owner_user, owner_service,
                version_cfg.versioning_snapshot_interval);

            CO_RETURN_IF(version_res.hasError(), createTypedResponse(BackendErrorResponse{version_res.error()}));
        }

        // -- 8. Mark session completed
        co_await db->execSqlCoro("UPDATE storage.upload_sessions "
                                 "SET status = 'completed', file_hash = $2, "
                                 "    compressed_size = (SELECT COALESCE(SUM(o.size), 0) "
                                 "                       FROM storage.file_objects fo "
                                 "                       JOIN storage.objects o ON o.id = fo.object_id "
                                 "                       WHERE fo.file_id = $3), "
                                 "    updated_at = NOW() WHERE id = $1",
            upload_id, file_hash, file_id);

        co_return createTypedResponse(tsp_req,
            UploadCompleteResponse{
                .upload_id = upload_id,
                .file_id = file_id,
                .file_hash = std::move(file_hash),
                .segment_count = final_segments.size(),
                .original_bytes = original_bytes,
                .is_encrypted = is_encrypted,
                .message = "Upload completed successfully",
            },
            k200OK);
    } catch (const std::exception& e) {
        removeUploadState(upload_id);
        ERROR_LOG("Complete upload error: {}", e.what());
        co_return createTypedResponse(BackendErrorResponse{"Failed completing upload", k500InternalServerError});
    }
}

Task<HttpResponsePtr> StorageApiHandler::handleAbortUploadSession(HttpRequestPtr tsp_req) {

    DEBUG_HTTP_REQUEST(tsp_req, "handleAbortUploadSession");

    std::string upload_id = uploadIdFromRequest(tsp_req, UploadIdSource::QueryOrJsonBody);

    CO_RETURN_IF(upload_id.empty(), createTypedResponse(BackendErrorResponse{"upload_id is required", k400BadRequest}));

    try {
        Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();

        CO_RETURN_IF(db_res.hasError(), createTypedResponse(BackendErrorResponse{db_res.error()}));

        drogon::orm::DbClientPtr db = db_res.value();

        const SessionActor actor = sessionActor(tsp_req);

        drogon::orm::Result res =
            co_await db->execSqlCoro("UPDATE storage.upload_sessions SET status = 'aborted', updated_at = NOW() WHERE id = $1 "
                                     "AND (user_id = $2 OR automated_service_id = $3)",
                upload_id, actor.user_id, actor.service_id);

        CO_RETURN_IF(res.affectedRows() == 0, createTypedResponse(BackendErrorResponse{"Upload session not found", k404NotFound}));

        co_return createTypedResponse(tsp_req, UploadAbortResponse{"Upload session aborted"}, k200OK);

    } catch (const std::exception& e) {
        ERROR_LOG("Abort upload error: {}", e.what());
        co_return createTypedResponse(BackendErrorResponse{"Failed aborting upload", k500InternalServerError});
    }
}

} // namespace sgrn::datastore::handlers::storage

#undef DEBUG_LOG
#undef INFO_LOG
#undef WARN_LOG
#undef ERROR_LOG
