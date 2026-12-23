#include <sgrn/datastore/DbError.hpp>
#include <sgrn/datastore/core/orm-glaze.hpp>
#include <sgrn/datastore/crypto/key-store.hpp>
#include <sgrn/datastore/plugins/threadpool/Threadpool.hpp>
#include <sgrn/datastore/services/helpers/storage.hpp>
#include <sgrn/datastore/services/permission-cache.hpp>
#include <sgrn/datastore/utils/helpers.hpp>
#include <sgrn/datastore/utils/safe-access.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/utils/compression.hpp>
#include <sgrn/utils/filesystem.hpp>
#include <sgrn/utils/hashing.hpp>
#include <sgrn/utils/jsoncpp.hpp>
#include <sgrn/utils/mime.hpp>
#include <sgrn/utils/strings.hpp>
#include <sgrn/utils/time.hpp>
#include <algorithm>
#include <fstream>
#include <orm/models/storage/Formats.h>
#include <orm/models/storage/Objects.h>
#include <random>

struct DomainIdRow {
    int64_t id{0};
};

namespace sgrn::datastore::services::storage
{
using namespace sgrn::datastore;
using namespace sgrn::utils;
using namespace drogon;
using Formats = drogon_model::sgrn::storage::Formats;

namespace helpers
{

namespace
{
struct IdRow {
    std::optional<int64_t> id;
};

struct ExistingFileRow {
    int64_t id{0};
    std::optional<std::string> key_id;
    bool is_encrypted{false};
};

struct DirectoryIdRow {
    std::optional<int64_t> dir_id;
};

struct ObjectKeyRow {
    std::string key;
};

struct FormatRow {
    int32_t id{0};
    std::string extension;
    std::string mime_type;
    std::optional<std::string> description;
};

struct DomainPermissionRow {
    std::string allowed_subpath;
    bool can_read{false};
    bool can_write{false};
    bool can_delete{false};
};

struct ServiceScopeRow {
    int32_t owner_id{0};
    std::optional<std::string> display_name;
    std::optional<int64_t> session_id;
};

struct UserScopeRow {
    int32_t owner_id{0};
    std::optional<int64_t> session_id;
};
} // namespace

// ============================================================================
// Hash Computation
// ============================================================================

Result<FileHash, BackendError> computeHashInMemory(std::string_view t_data) {
    FileHash result;
    Result<std::string> hash = utils::computeSha512Data(t_data, utils::HashEncoding::base64url);
    RETURN_ERROR_IF(!hash.has_value(), BackendError(BackendErrorKind::Hashing, std::move(hash.error())));
    result.key = std::move(hash.value());
    result.sha512_hex = result.key;
    result.original_size = t_data.size();
    return result;
}

Result<std::string, BackendError> computeSha512InMemory(std::string_view t_data) {
    Result<std::string> hash = utils::computeSha512Data(t_data, utils::HashEncoding::base64url);
    RETURN_ERROR_IF(!hash.has_value(), BackendError(BackendErrorKind::Hashing, std::move(hash.error())));
    return std::move(hash.value());
}

Result<FileHash, BackendError> computeHashFromFile(const fs::path& t_file_path) {
    FileHash result;
    Result<std::string> hash = utils::computeSha512File(t_file_path, utils::HashEncoding::base64url);
    RETURN_ERROR_IF(!hash.has_value(), BackendError(BackendErrorKind::Hashing, std::move(hash.error())));
    result.key = std::move(hash.value());
    result.sha512_hex = result.key;
    result.original_size = fs::file_size(t_file_path);
    return result;
}

Result<std::string, BackendError> computeSha512FromFile(const fs::path& t_file_path) {
    Result<std::string> hash = utils::computeSha512File(t_file_path, utils::HashEncoding::base64url);
    RETURN_ERROR_IF(!hash.has_value(), BackendError(BackendErrorKind::Hashing, std::move(hash.error())));
    return std::move(hash.value());
}

namespace
{
// Runs a blocking callable on the CPU pool owned by the Threadpool plugin and
// maps any escaping exception to a BackendError of the given kind.
//
// Every parameter is taken BY VALUE on purpose: drogon::Task is lazy, so a
// reference parameter would dangle as soon as a non-coroutine caller returns
// this Task directly (which the wrappers below do to avoid their own frame).
template <typename R, typename F>
Task<Result<R, BackendError>> runOnCpuPool(BackendErrorKind t_kind, const char* t_what, F t_fn) {
    Result<plugins::Threadpool*, BackendError> tp_res = core::getPlugin<plugins::Threadpool>();
    CO_RETURN_ERROR_IF(!tp_res, tp_res.error());
    co_return co_await tp_res.value()->run([fn = std::move(t_fn), t_kind, t_what]() mutable -> Result<R, BackendError> {
        try {
            return fn();
        } catch (const std::exception& ex) {
            return BackendError(t_kind, std::format("{}: {}", t_what, ex.what()));
        }
    });
}
} // namespace

Task<Result<FileHash, BackendError>> computeHashFromFileAsync(fs::path t_file_path) {
    return runOnCpuPool<FileHash>(BackendErrorKind::Hashing, "Hash computation failed",
        [t_path = std::move(t_file_path)]() -> Result<FileHash, BackendError> { return computeHashFromFile(t_path); });
}

drogon::Task<Result<std::string, BackendError>> computeSha512FromFileAsync(fs::path t_file_path) {
    return runOnCpuPool<std::string>(BackendErrorKind::Hashing, "SHA512 computation failed",
        [t_path = std::move(t_file_path)]() -> Result<std::string, BackendError> { return computeSha512FromFile(t_path); });
}

// ============================================================================
// Compression Utilities
// ============================================================================

Task<Result<std::string, BackendError>> compressInMemory(std::string t_data, uint8_t t_compression_level) {
    return runOnCpuPool<std::string>(BackendErrorKind::Compression, "Compression failed",
        [buffer = std::move(t_data), level = t_compression_level]() -> Result<std::string, BackendError> {
            Result<std::string> comp_res = utils::compressStringZstd(buffer, level);
            RETURN_ERROR_IF(!comp_res, BackendError(BackendErrorKind::Compression, std::move(comp_res.error())));
            return std::move(comp_res.value());
        });
}

Result<fs::path, BackendError> compressFile(const fs::path& t_input_path, const fs::path& t_output_path, uint8_t t_compression_level) {
    Result<size_t> tp_res = sgrn::utils::compression::compressFileStreamingZstd(t_input_path, t_output_path, t_compression_level);
    if (!tp_res.has_value()) {
        RETURN_ERROR(BackendError(BackendErrorKind::Runtime, std::format("Compression failed: {}", tp_res.error())));
    }
    return t_output_path;
}

Task<Result<fs::path, BackendError>> compressFileAsync(fs::path t_input_path, fs::path t_output_path, uint8_t t_compression_level) {
    return runOnCpuPool<fs::path>(BackendErrorKind::Runtime, "Compression failed",
        [in = std::move(t_input_path), out = std::move(t_output_path), level = t_compression_level]() -> Result<fs::path, BackendError> {
            Result<size_t> comp_res = utils::compression::compressFileStreamingZstd(in, out, level);
            RETURN_ERROR_IF(comp_res.hasError(), BackendError(BackendErrorKind::Runtime, std::move(comp_res.error())));
            return out;
        });
}

// ============================================================================
// Database Operations
// ============================================================================

Task<Result<int64_t, BackendError>> insertObject(drogon::orm::DbClientPtr tsp_db_client, std::string t_bucket, std::string t_key,
    size_t t_size, size_t t_original_size, std::string t_sha512, bool t_is_compressed, std::optional<std::string> t_compression_algorithm,
    std::optional<uint8_t> t_compression_level) {
    try {
        static constexpr char kQuery[] = "SELECT storage.upsert_object($1, $2, $3, $4, $5, 'GARAGE', $6, $7, $8) AS id";
        drogon::orm::Result result =
            co_await tsp_db_client->execSqlCoro(kQuery, std::move(t_bucket), std::move(t_key), static_cast<int64_t>(t_size),
                static_cast<int64_t>(t_original_size), std::move(t_sha512), t_is_compressed, t_compression_algorithm,
                t_compression_level.has_value() ? std::optional<int32_t>(static_cast<int32_t>(*t_compression_level)) : std::nullopt);

        if (result.empty()) {
            CO_RETURN_ERROR(BackendError(BackendErrorKind::Database, "Failed to upsert object: no ID returned"));
        }
        const IdRow row = sgrn::orm::fromRow<IdRow, kQuery>(result[0]);
        if (!row.id) {
            CO_RETURN_ERROR(BackendError(BackendErrorKind::Database, "Failed to upsert object: no ID returned"));
        }
        co_return *row.id;
    } catch (const std::exception& ex) {
        CO_RETURN_ERROR(BackendError(BackendErrorKind::Database, std::format("Failed to upsert object: {}", ex.what())));
    }
}

Task<Result<void, BackendError>> updateObjectChunking(drogon::orm::DbClientPtr tsp_db_client, int64_t t_object_id,
    std::string_view t_upload_mode, std::optional<int64_t> t_part_count, std::optional<int64_t> t_part_size_bytes) {
    try {
        co_await tsp_db_client->execSqlCoro(
            "UPDATE storage.objects SET upload_mode = $2, part_count = $3, part_size_bytes = $4 WHERE id = $1", t_object_id,
            std::string(t_upload_mode), t_part_count, t_part_size_bytes);
        co_return {};
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, std::format("Failed to stamp chunking trace: {}", ex.what()));
    }
}

Task<Result<int64_t, BackendError>> insertFile(drogon::orm::DbClientPtr tsp_db_client, std::string t_name, int64_t t_object_id,
    std::optional<int32_t> t_user_id, std::optional<int32_t> t_automated_service_id, int64_t t_session_id, std::string t_extension,
    std::optional<int64_t> t_directory_id, std::string t_domain, std::optional<std::string> t_key_id, bool t_is_encrypted,
    bool t_versioning_enabled, std::optional<std::string> t_organisation) {
    try {
        // A domain file belongs to the domain namespace, never to the
        // uploader's personal/service namespace.  Keeping the actor id here
        // makes the same row eligible for personal-owner queries and is the
        // source of the cross-scope appearance bug.
        const bool domain_scoped = !t_domain.empty();
        if (domain_scoped) {
            t_user_id.reset();
            t_automated_service_id.reset();
        }
        // The formats registry decides what counts as a format: store the
        // canonical (lowercased) extension only when storage.formats has a row
        // for the suffix, otherwise NULL — the suffix then simply remains part
        // of the stored name.
        std::optional<std::string> stored_extension;
        if (!t_extension.empty()) {
            std::optional<Formats> t_format = co_await getFormat(tsp_db_client, t_extension);
            if (t_format.has_value() && t_format->getExtension())
                stored_extension = *t_format->getExtension();
        }

        // Resolve domain_id from domain label and organisation to prevent
        // cross-scope leaks when two orgs share the same domain label.
        struct DomainIdRow {
            int64_t id;
        };
        std::optional<int64_t> domain_id_opt;
        if (domain_scoped && t_organisation.has_value()) {
            // Look up domain_id from core.domains using organisation and domain name
            drogon::orm::Result dom_res = co_await tsp_db_client->execSqlCoro(
                "SELECT id FROM core.domains WHERE name = $1 AND organisation = $2", t_domain, *t_organisation);
            if (!dom_res.empty()) {
                // Access the 'id' column from the first row directly.
                // dom_res[0] is the first row, dom_res[0][0] is the first Field.
                // Use the Field's conversion to get the int64 value.
                const auto& first_field = dom_res[0][0];
                if (!first_field.isNull()) {
                    // Field can be converted to string via c_str(), or we can use the raw value
                    domain_id_opt = std::stoll(first_field.c_str());
                }
            }
        }

        // 1. Check if this logical file entry already exists in the destination
        std::optional<drogon::orm::Result> existing_res_opt;

        if (domain_scoped) {
            // Use domain_id for organisation-scoped lookups instead of bare domain label
            // to prevent cross-org leaks when two orgs share the same domain label.
            int64_t did = domain_id_opt.has_value() ? domain_id_opt.value() : 0;
            if (t_directory_id.has_value()) {
                existing_res_opt =
                    co_await tsp_db_client->execSqlCoro("SELECT id, key_id, is_encrypted FROM storage.files "
                                                        "WHERE domain_id = $1 AND directory_id = $2 AND name = $3 FOR UPDATE",
                        did, *t_directory_id, t_name);
            } else {
                existing_res_opt =
                    co_await tsp_db_client->execSqlCoro("SELECT id, key_id, is_encrypted FROM storage.files "
                                                        "WHERE domain_id = $1 AND directory_id IS NULL AND name = $2 FOR UPDATE",
                        did, t_name);
            }
        } else if (t_automated_service_id.has_value()) {
            if (t_directory_id.has_value()) {
                existing_res_opt = co_await tsp_db_client->execSqlCoro(
                    "SELECT id, key_id, is_encrypted FROM storage.files "
                    "WHERE automated_service_id = $1 AND domain IS NULL AND directory_id = $2 AND name = $3 FOR UPDATE",
                    *t_automated_service_id, *t_directory_id, t_name);
            } else {
                existing_res_opt = co_await tsp_db_client->execSqlCoro(
                    "SELECT id, key_id, is_encrypted FROM storage.files "
                    "WHERE automated_service_id = $1 AND domain IS NULL AND directory_id IS NULL AND name = $2 FOR UPDATE",
                    *t_automated_service_id, t_name);
            }
        } else if (t_user_id.has_value()) {
            if (t_directory_id.has_value()) {
                existing_res_opt = co_await tsp_db_client->execSqlCoro(
                    "SELECT id, key_id, is_encrypted FROM storage.files "
                    "WHERE user_id = $1 AND domain IS NULL AND directory_id = $2 AND name = $3 FOR UPDATE",
                    *t_user_id, *t_directory_id, t_name);
            } else {
                existing_res_opt = co_await tsp_db_client->execSqlCoro(
                    "SELECT id, key_id, is_encrypted FROM storage.files "
                    "WHERE user_id = $1 AND domain IS NULL AND directory_id IS NULL AND name = $2 FOR UPDATE",
                    *t_user_id, t_name);
            }
        }

        if (existing_res_opt && !existing_res_opt->empty()) {
            const ExistingFileRow existing = sgrn::orm::fromRowByName<ExistingFileRow>((*existing_res_opt)[0]);
            const int64_t file_id = existing.id;
            const bool old_is_encrypted = existing.is_encrypted;
            const std::string old_key_id = existing.key_id.value_or("");

            if (t_versioning_enabled) {
                co_await tsp_db_client->execSqlCoro(
                    "SELECT storage.snapshot_head_as_version($1, $2, $3)", file_id, t_user_id, t_automated_service_id);
            } else if (old_is_encrypted && !old_key_id.empty() && (!t_key_id.has_value() || *t_key_id != old_key_id)) {
                if (sgrn::datastore::crypto::SqliteKeyProvider* ks = sgrn::datastore::crypto::getKeyStore()) {
                    (void)ks->shred(old_key_id);
                }
            }

            // Update logical file entry
            co_await tsp_db_client->execSqlCoro("UPDATE storage.files "
                                                "SET session_id = $2, extension = $3, key_id = $4, is_encrypted = $5, created_at = NOW() "
                                                "WHERE id = $1",
                file_id, t_session_id, stored_extension, t_key_id, t_is_encrypted);

            // Clean up any stale secondary parts from prior multipart uploads
            co_await tsp_db_client->execSqlCoro("DELETE FROM storage.file_objects WHERE file_id = $1 AND part_index > 0", file_id);

            // Map the primary object (part_index = 0) to the new storage object
            co_await tsp_db_client->execSqlCoro(
                "INSERT INTO storage.file_objects (file_id, object_id, part_index, role) "
                "VALUES ($1, $2, 0, 'primary') "
                "ON CONFLICT (file_id, part_index) DO UPDATE SET object_id = EXCLUDED.object_id, role = EXCLUDED.role",
                file_id, t_object_id);

            co_return file_id;
        }

        // 2. New file insert with collision fallback
        // co_await is not allowed inside a catch handler, so we use a flag to
        // detect a duplicate-key violation and perform the fallback after the try/catch.
        bool need_fallback = false;
        std::optional<drogon::orm::Result> tp_res_opt;
        try {
            tp_res_opt = co_await tsp_db_client->execSqlCoro(
                "INSERT INTO storage.files (name, user_id, automated_service_id, session_id, extension, directory_id, domain, key_id, "
                "is_encrypted) "
                "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9) RETURNING id",
                t_name, t_user_id, t_automated_service_id, t_session_id, stored_extension, t_directory_id,
                t_domain.empty() ? std::optional<std::string>(std::nullopt) : std::optional<std::string>(t_domain), t_key_id,
                t_is_encrypted);
        } catch (const drogon::orm::DrogonDbException& ex) {
            std::string err_str = ex.base().what();
            if (err_str.find("uq_files") != std::string::npos ||
                err_str.find("duplicate key value violates unique constraint") != std::string::npos) {
                need_fallback = true;
            } else {
                throw;
            }
        }

        if (need_fallback) {
            std::optional<drogon::orm::Result> retry_res_opt;
            if (domain_scoped) {
                retry_res_opt = co_await tsp_db_client->execSqlCoro(
                    "SELECT id FROM storage.files WHERE domain = $1 AND directory_id IS NOT DISTINCT FROM $2 AND name = $3", t_domain,
                    t_directory_id, t_name);
            } else if (t_automated_service_id.has_value()) {
                retry_res_opt = co_await tsp_db_client->execSqlCoro("SELECT id FROM storage.files WHERE automated_service_id = $1 AND "
                                                                    "domain IS NULL AND directory_id IS NOT DISTINCT FROM $2 AND name = $3",
                    *t_automated_service_id, t_directory_id, t_name);
            } else if (t_user_id.has_value()) {
                retry_res_opt = co_await tsp_db_client->execSqlCoro("SELECT id FROM storage.files WHERE user_id = $1 AND domain IS NULL "
                                                                    "AND directory_id IS NOT DISTINCT FROM $2 AND name = $3",
                    *t_user_id, t_directory_id, t_name);
            }
            if (retry_res_opt && !retry_res_opt->empty()) {
                const int64_t file_id = sgrn::orm::fromRowByName<IdRow>((*retry_res_opt)[0]).id.value();
                if (t_versioning_enabled) {
                    co_await tsp_db_client->execSqlCoro(
                        "SELECT storage.snapshot_head_as_version($1, $2, $3)", file_id, t_user_id, t_automated_service_id);
                }
                co_await tsp_db_client->execSqlCoro(
                    "UPDATE storage.files "
                    "SET session_id = $2, extension = $3, key_id = $4, is_encrypted = $5, created_at = NOW() "
                    "WHERE id = $1",
                    file_id, t_session_id, stored_extension, t_key_id, t_is_encrypted);
                co_await tsp_db_client->execSqlCoro("DELETE FROM storage.file_objects WHERE file_id = $1 AND part_index > 0", file_id);
                co_await tsp_db_client->execSqlCoro(
                    "INSERT INTO storage.file_objects (file_id, object_id, part_index, role) "
                    "VALUES ($1, $2, 0, 'primary') "
                    "ON CONFLICT (file_id, part_index) DO UPDATE SET object_id = EXCLUDED.object_id, role = EXCLUDED.role",
                    file_id, t_object_id);
                co_return file_id;
            }
            CO_RETURN_ERROR(BackendError(BackendErrorKind::Database, "Duplicate key but could not find conflicting file row"));
        }

        if (!tp_res_opt || tp_res_opt->empty()) {
            CO_RETURN_ERROR(BackendError(BackendErrorKind::Database, "Failed to insert file"));
        }
        const int64_t file_id = sgrn::orm::fromRowByName<IdRow>((*tp_res_opt)[0]).id.value();

        co_await tsp_db_client->execSqlCoro(
            "INSERT INTO storage.file_objects (file_id, object_id, part_index, role) VALUES ($1, $2, 0, 'primary')", file_id, t_object_id);

        co_return file_id;
    } catch (const drogon::orm::DrogonDbException& ex) {
        CO_RETURN_ERROR(toBackendError(ex));
    } catch (const std::exception& ex) {
        CO_RETURN_ERROR(BackendError(BackendErrorKind::Database, std::format("Failed to insert file: {}", ex.what())));
    }
}

Task<Result<std::optional<int64_t>, BackendError>> resolveDirectoryPath(drogon::orm::DbClientPtr tsp_db_client,
    std::optional<int32_t> t_user_id, std::optional<int32_t> t_automated_service_id, int64_t t_session_id, std::string t_virtual_path,
    std::string t_domain) {
    try {
        if (t_virtual_path.empty() || t_virtual_path == "/") {
            co_return std::optional<int64_t>(std::nullopt);
        }

        std::string dir_path = fs::path(t_virtual_path).parent_path().string();
        if (dir_path.empty() || dir_path == "." || dir_path == "/") {
            co_return std::optional<int64_t>(std::nullopt);
        }

        static constexpr char kQuery[] = "SELECT storage.ensure_directory_path($1, $2, $3, $4, $5) AS dir_id";
        drogon::orm::Result tp_res = co_await tsp_db_client->execSqlCoro(kQuery, t_user_id, t_automated_service_id, t_session_id, dir_path,
            t_domain.empty() ? std::optional<std::string>(std::nullopt) : std::optional<std::string>(t_domain));

        if (tp_res.empty()) {
            co_return std::optional<int64_t>(std::nullopt);
        }
        co_return sgrn::orm::fromRow<DirectoryIdRow, kQuery>(tp_res[0]).dir_id;
    } catch (const drogon::orm::DrogonDbException& ex) {
        CO_RETURN_ERROR(toBackendError(ex));
    } catch (const std::exception& ex) {
        CO_RETURN_ERROR(BackendError(BackendErrorKind::Database, std::format("Failed to resolve directory: {}", ex.what())));
    }
}

Task<Result<std::optional<int64_t>, BackendError>> ensureDirectoryPath(drogon::orm::DbClientPtr tsp_db_client,
    std::optional<int32_t> t_user_id, std::optional<int32_t> t_automated_service_id, int64_t t_session_id, std::string t_virtual_path,
    std::string t_domain) {
    try {
        if (t_virtual_path.empty() || t_virtual_path == "/") {
            co_return std::optional<int64_t>(std::nullopt);
        }

        static constexpr char kQuery[] = "SELECT storage.ensure_directory_path($1, $2, $3, $4, $5) AS dir_id";
        drogon::orm::Result tp_res = co_await tsp_db_client->execSqlCoro(kQuery, t_user_id, t_automated_service_id, t_session_id,
            t_virtual_path, t_domain.empty() ? std::optional<std::string>(std::nullopt) : std::optional<std::string>(t_domain));

        if (tp_res.empty()) {
            co_return std::optional<int64_t>(std::nullopt);
        }
        co_return sgrn::orm::fromRow<DirectoryIdRow, kQuery>(tp_res[0]).dir_id;
    } catch (const drogon::orm::DrogonDbException& ex) {
        CO_RETURN_ERROR(toBackendError(ex));
    } catch (const std::exception& ex) {
        CO_RETURN_ERROR(BackendError(BackendErrorKind::Database, std::format("Failed to ensure directory: {}", ex.what())));
    }
}

Task<std::optional<UserFileRecord>> getFile(drogon::orm::DbClientPtr tsp_db_client, int64_t t_file_id) {
    try {
        static constexpr char kQuery[] =
            "SELECT f.id, f.name, f.full_path, fo.object_id, f.user_id, f.automated_service_id, f.session_id, f.extension, "
            "f.directory_id, f.created_at, f.key_id, f.is_encrypted, so.is_compressed AS is_compressed_, "
            "so.compression_algorithm, so.compression_level "
            "FROM storage.files f JOIN storage.file_objects fo ON fo.file_id = f.id AND fo.part_index = 0 "
            "JOIN storage.objects so ON fo.object_id = so.id WHERE f.id = $1";
        drogon::orm::Result tp_res = co_await tsp_db_client->execSqlCoro(kQuery, t_file_id);

        if (tp_res.empty())
            co_return std::nullopt;
        co_return ::sgrn::datastore::orm::fromRow<UserFileRecord, kQuery>(tp_res[0]);
    } catch (...) {
        co_return std::nullopt;
    }
}

Task<std::optional<UserFileRecord>> findFileByPath(drogon::orm::DbClientPtr tsp_db_client, const ScopeContext& t_ctx) {
    try {
        const std::string query =
            !t_ctx.domain.empty()
                ? "SELECT f.id, f.name, f.full_path, fo.object_id, f.user_id, f.automated_service_id, f.session_id, "
                  "f.extension, f.directory_id, f.created_at, f.key_id, f.is_encrypted, so.is_compressed AS is_compressed_, "
                  "so.compression_algorithm, "
                  "so.compression_level FROM storage.files f JOIN storage.file_objects fo ON fo.file_id = f.id AND fo.part_index = 0 "
                  "JOIN storage.objects so ON fo.object_id = so.id WHERE f.domain = $1 AND f.full_path = $2"
            : t_ctx.is_automated_service
                ? "SELECT f.id, f.name, f.full_path, fo.object_id, f.user_id, f.automated_service_id, f.session_id, "
                  "f.extension, f.directory_id, f.created_at, f.key_id, f.is_encrypted, so.is_compressed AS is_compressed_, "
                  "so.compression_algorithm, "
                  "so.compression_level FROM storage.files f JOIN storage.file_objects fo ON fo.file_id = f.id AND fo.part_index = 0 "
                  "JOIN storage.objects so ON fo.object_id = so.id "
                  "WHERE f.automated_service_id = $1 AND f.domain IS NULL AND f.full_path = $2"
                : "SELECT f.id, f.name, f.full_path, fo.object_id, f.user_id, f.automated_service_id, f.session_id, "
                  "f.extension, f.directory_id, f.created_at, f.key_id, f.is_encrypted, so.is_compressed AS is_compressed_, "
                  "so.compression_algorithm, "
                  "so.compression_level FROM storage.files f JOIN storage.file_objects fo ON fo.file_id = f.id AND fo.part_index = 0 "
                  "JOIN storage.objects so ON fo.object_id = so.id "
                  "WHERE f.user_id = $1 AND f.domain IS NULL AND f.full_path = $2";

        drogon::orm::Result tp_res = !t_ctx.domain.empty() ? co_await tsp_db_client->execSqlCoro(query, t_ctx.domain, t_ctx.actual_path)
                                                           : co_await tsp_db_client->execSqlCoro(query, t_ctx.owner_id, t_ctx.actual_path);
        if (tp_res.empty())
            co_return std::nullopt;
        co_return ::sgrn::datastore::orm::fromRowByName<UserFileRecord>(tp_res[0]);
    } catch (...) {
        co_return std::nullopt;
    }
}

Task<std::optional<std::string>> getObjectKey(drogon::orm::DbClientPtr tsp_db_client, int64_t t_object_id) {
    try {
        static constexpr char kQuery[] = "SELECT key FROM storage.objects WHERE id = $1";
        drogon::orm::Result tp_res = co_await tsp_db_client->execSqlCoro(kQuery, t_object_id);
        if (tp_res.empty())
            co_return std::nullopt;
        co_return sgrn::orm::fromRow<ObjectKeyRow, kQuery>(tp_res[0]).key;
    } catch (...) {
        co_return std::nullopt;
    }
}

Task<std::optional<Formats>> getFormat(drogon::orm::DbClientPtr tsp_db_client, std::string t_extension) {
    try {
        // storage.formats.extension is lower-case by constraint; callers may
        // pass the suffix as it appears in the file name.
        std::transform(t_extension.begin(), t_extension.end(), t_extension.begin(),
            [](unsigned char t_c) { return static_cast<char>(std::tolower(t_c)); });
        static constexpr char kQuery[] = "SELECT id, extension, mime_type, description FROM storage.formats WHERE extension = $1";
        drogon::orm::Result tp_res = co_await tsp_db_client->execSqlCoro(kQuery, t_extension);
        if (tp_res.empty())
            co_return std::nullopt;
        const FormatRow row = sgrn::orm::fromRow<FormatRow, kQuery>(tp_res[0]);
        Formats fmt;
        fmt.setId(row.id);
        fmt.setExtension(row.extension);
        fmt.setMimeType(row.mime_type);
        if (row.description)
            fmt.setDescription(*row.description);
        co_return fmt;
    } catch (...) {
        co_return std::nullopt;
    }
}

// ============================================================================
// Temp File Management
// ============================================================================

Result<sgrn::utils::filesystem::TempFileGuard, BackendError> saveToTempFile(const drogon::HttpFile& t_file) {
    try {
        fs::path temp_path = sgrn::utils::filesystem::generateTempPath("upload_");
        std::ofstream output(temp_path, std::ios::binary);
        if (!output) {
            RETURN_ERROR(BackendError(BackendErrorKind::Filesystem, std::format("Failed to create temp file: {}", temp_path.string())));
        }
        output.write(t_file.fileData(), t_file.fileLength());
        output.close();
        return sgrn::utils::filesystem::TempFileGuard(temp_path);
    } catch (const std::exception& ex) {
        RETURN_ERROR(BackendError(BackendErrorKind::Filesystem, std::format("Failed to save temp file: {}", ex.what())));
    }
}

Result<sgrn::utils::filesystem::TempFileGuard, BackendError> saveToTempFile(const std::string& t_data) {
    try {
        fs::path temp_path = sgrn::utils::filesystem::generateTempPath("download_");
        std::ofstream output(temp_path, std::ios::binary);
        if (!output) {
            RETURN_ERROR(BackendError(BackendErrorKind::Filesystem, std::format("Failed to create temp file: {}", temp_path.string())));
        }
        output.write(t_data.data(), t_data.size());
        output.close();
        return sgrn::utils::filesystem::TempFileGuard(temp_path);
    } catch (const std::exception& ex) {
        RETURN_ERROR(BackendError(BackendErrorKind::Filesystem, std::format("Failed to save temp file: {}", ex.what())));
    }
}

// ============================================================================
// Sub-coroutines
// ============================================================================

Task<Result<UserFileRecord, BackendError>> fetchFileRecord(drogon::orm::DbClientPtr tsp_db_client, const ScopeContext& t_ctx) {
    std::optional<UserFileRecord> opt = co_await findFileByPath(tsp_db_client, t_ctx);
    if (!opt.has_value()) {
        CO_RETURN_ERROR(BackendError(BackendErrorKind::Database, "File not found or access denied"));
    }
    co_return std::move(*opt);
}

Task<Result<std::string, BackendError>> resolveObjectKey(drogon::orm::DbClientPtr tsp_db_client, int64_t t_object_id) {
    std::optional<std::string> opt_key = co_await getObjectKey(tsp_db_client, t_object_id);
    if (!opt_key.has_value()) {
        CO_RETURN_ERROR(BackendError(BackendErrorKind::Database, "Object key not found in database"));
    }
    co_return std::move(opt_key.value());
}

Task<Result<ScopeContext, BackendError>> resolveScopeSession(drogon::orm::DbClientPtr tsp_db_client,
    const ::sgrn::datastore::auth::SessionClaims& t_session, StorageScope t_scope, const std::string& t_path) {
    ScopeContext t_ctx;
    t_ctx.t_session_id = t_session.session_id;
    t_ctx.actual_path = t_path;
    t_ctx.is_virtual_root = false;

    if (t_scope == StorageScope::Personal) {
        if (t_session.user.automated_service_id) {
            t_ctx.owner_id = *t_session.user.automated_service_id;
            t_ctx.is_automated_service = true;
            t_ctx.t_automated_service_id = t_ctx.owner_id;
            // M2M automated services default to Write-Only (no deletion allowed) for safety!
            t_ctx.can_read = true;
            t_ctx.can_write = true;
            t_ctx.can_delete = false;
        } else {
            t_ctx.owner_id = t_session.user.id;
            t_ctx.is_user = true;
            t_ctx.user_id = t_ctx.owner_id;
            t_ctx.can_read = t_session.user.can_read_personal;
            t_ctx.can_write = t_session.user.can_write_personal;
            t_ctx.can_delete = t_session.user.can_delete_personal;
        }
        co_return t_ctx;
    }

    if (t_scope == StorageScope::Domain) {
        if (t_path == "/" || t_path.empty() || t_path == "/domains" || t_path == "/domains/") {
            t_ctx.is_virtual_root = true;
            t_ctx.can_write = false;
            t_ctx.can_delete = false;
            co_return t_ctx;
        }
        // Resolve target domain name from VFS path: /domains/<domain_name>/users/<email>/...
        std::string path_no_slash = (t_path.front() == '/') ? t_path.substr(1) : t_path;
        std::string target_domain = "";

        if (path_no_slash.rfind("domains/", 0) == 0) {
            std::string rem = path_no_slash.substr(8);
            std::string::size_type next_slash = rem.find('/');
            if (next_slash == std::string::npos) {
                target_domain = rem;
                t_ctx.actual_path = "/";
            } else {
                target_domain = rem.substr(0, next_slash);
                t_ctx.actual_path = rem.substr(next_slash);
            }
        } else {
            std::string::size_type next_slash = path_no_slash.find('/');
            if (next_slash == std::string::npos) {
                target_domain = path_no_slash;
                t_ctx.actual_path = "/";
            } else {
                target_domain = path_no_slash.substr(0, next_slash);
                t_ctx.actual_path = path_no_slash.substr(next_slash);
            }
        }

        t_ctx.domain = target_domain;

        const std::string& actor_domain = t_session.user.domain;
        const std::string& actor_role = t_session.user.role.name;
        const std::string& session_org = t_session.user.organisation;

        // A bare domain name is only meaningful inside the caller's
        // organisation.  Never let an admin's role turn a name shared by two
        // tenants into an arbitrary cross-tenant selector.
        drogon::orm::Result domain_rows = co_await tsp_db_client->execSqlCoro(
            "SELECT organisation FROM core.domains WHERE name = $1 AND organisation = $2", target_domain, session_org);
        if (domain_rows.empty()) {
            CO_RETURN_ERROR(BackendError(BackendErrorKind::Auth, "Access Denied: domain is outside the caller organisation."));
        }

        // Zero-Trust verification: enforce operational boundaries
        if (actor_role != "global_admin" && actor_role != "admin") {
            if (actor_domain != target_domain) {
                CO_RETURN_ERROR(
                    BackendError(BackendErrorKind::Auth, "Access Denied: Actor domain does not match target operational domain space."));
            }
        }

        if (t_session.user.automated_service_id) {
            t_ctx.owner_id = *t_session.user.automated_service_id;
            t_ctx.is_automated_service = true;
            t_ctx.t_automated_service_id = t_ctx.owner_id;
        } else {
            t_ctx.owner_id = t_session.user.id;
            t_ctx.is_user = true;
            t_ctx.user_id = t_ctx.owner_id;
        }

        // Fetch Domain-specific capabilities for non-administrators (5s TTL cache + invalidation on grant/revoke)
        if (actor_role != "global_admin" && actor_role != "admin") {
            sgrn::datastore::services::DomainPermissionCache& perm_cache = sgrn::datastore::services::DomainPermissionCache::instance();
            std::optional<sgrn::datastore::services::CachedDomainPermission> cached_perm =
                perm_cache.get(t_ctx.user_id.value(), session_org, target_domain);
            if (cached_perm.has_value()) {
                if (!cached_perm.value().found) {
                    CO_RETURN_ERROR(
                        BackendError(BackendErrorKind::Auth, "Access Denied: No domain capability permissions configured for this user."));
                }
                t_ctx.allowed_subpath = cached_perm.value().allowed_subpath;
                t_ctx.can_read = cached_perm.value().can_read;
                t_ctx.can_write = cached_perm.value().can_write;
                t_ctx.can_delete = cached_perm.value().can_delete;
            } else {
                static constexpr char kDomainPermissionsQuery[] =
                    "SELECT allowed_subpath, can_read, can_write, can_delete FROM core.user_domain_permissions "
                    "WHERE user_id = $1 AND organisation = $2 AND domain = $3";
                drogon::orm::Result perm_res =
                    co_await tsp_db_client->execSqlCoro(kDomainPermissionsQuery, t_ctx.user_id.value(), session_org, target_domain);
                if (perm_res.empty()) {
                    perm_cache.put(t_ctx.user_id.value(), session_org, target_domain, {false, "/", false, false, false});
                    // Zero-Trust Default: access denied if no capability is registered
                    CO_RETURN_ERROR(
                        BackendError(BackendErrorKind::Auth, "Access Denied: No domain capability permissions configured for this user."));
                } else {
                    const DomainPermissionRow permissions = sgrn::orm::fromRow<DomainPermissionRow, kDomainPermissionsQuery>(perm_res[0]);
                    t_ctx.allowed_subpath = permissions.allowed_subpath;
                    t_ctx.can_read = permissions.can_read;
                    t_ctx.can_write = permissions.can_write;
                    t_ctx.can_delete = permissions.can_delete;
                    perm_cache.put(t_ctx.user_id.value(), session_org, target_domain,
                        {true, permissions.allowed_subpath, permissions.can_read, permissions.can_write, permissions.can_delete});
                }
            }

            // Sandbox boundary check: ensure traverse is constrained inside the allowed subpath
            if (t_ctx.allowed_subpath != "/") {
                std::string check_path = t_ctx.actual_path;
                if (check_path.empty() || check_path.front() != '/')
                    check_path = "/" + check_path;
                std::string rule_path = t_ctx.allowed_subpath;
                if (rule_path.empty() || rule_path.front() != '/')
                    rule_path = "/" + rule_path;

                const bool exact = check_path == rule_path;
                const bool descendant = check_path.size() > rule_path.size() && check_path.rfind(rule_path + "/", 0) == 0;
                if (!exact && !descendant) {
                    CO_RETURN_ERROR(BackendError(
                        BackendErrorKind::Auth, "Access Denied: Path is outside your operational sandbox boundary (" + rule_path + ")."));
                }
            }
        }
        co_return t_ctx;
    }

    const std::string& role = t_session.user.role.name;
    if (role != "admin") {
        CO_RETURN_ERROR(BackendError(BackendErrorKind::Auth, "Admin access required for this scope"));
    }

    if (t_path == "/" || t_path.empty()) {
        t_ctx.is_virtual_root = true;
        t_ctx.can_write = false;
        t_ctx.can_delete = false;
        co_return t_ctx;
    }

    const std::string& organisation = t_session.user.organisation;

    std::string path_no_slash = (t_path.front() == '/') ? t_path.substr(1) : t_path;
    std::string::size_type first_slash_pos = path_no_slash.find('/');

    std::string target_identifier;
    if (first_slash_pos == std::string::npos) {
        target_identifier = path_no_slash;
        t_ctx.actual_path = "/";
    } else {
        target_identifier = path_no_slash.substr(0, first_slash_pos);
        t_ctx.actual_path = path_no_slash.substr(first_slash_pos);
    }

    std::optional<drogon::orm::Result> tp_res;
    try {
        if (t_scope == StorageScope::AutomatedServices) {
            t_ctx.is_automated_service = true;
            tp_res = co_await tsp_db_client->execSqlCoro(
                "SELECT a.id AS owner_id, a.name AS display_name, s.id AS session_id FROM core.automated_services a "
                "LEFT JOIN core.sessions s ON s.automated_service_id = a.id AND s.terminated_at IS NULL "
                "WHERE a.token = $1 AND a.organisation = $2 ORDER BY s.created_at DESC NULLS LAST LIMIT 1",
                target_identifier, organisation);
            if (tp_res->empty()) {
                tp_res = co_await tsp_db_client->execSqlCoro(
                    "SELECT a.id AS owner_id, a.name AS display_name, s.id AS session_id FROM core.automated_services a "
                    "LEFT JOIN core.sessions s ON s.automated_service_id = a.id WHERE a.token = $1 AND a.organisation = $2 ORDER BY "
                    "s.created_at DESC NULLS LAST "
                    "LIMIT 1",
                    target_identifier, organisation);
            }
        } else if (t_scope == StorageScope::Users) {
            t_ctx.is_user = true;
            drogon::orm::Result res_tmp = co_await tsp_db_client->execSqlCoro(
                "SELECT u.id AS owner_id, s.id AS session_id FROM core.users u "
                "LEFT JOIN core.sessions s ON s.user_id = u.id AND s.terminated_at IS NULL "
                "WHERE u.email = $1 AND u.organisation = $2 ORDER BY s.created_at DESC NULLS LAST LIMIT 1",
                target_identifier, organisation);
            tp_res = std::move(res_tmp);
            if (tp_res->empty()) {
                res_tmp = co_await tsp_db_client->execSqlCoro("SELECT u.id AS owner_id, s.id AS session_id FROM core.users u "
                                                              "LEFT JOIN core.sessions s ON s.user_id = u.id WHERE u.email = $1 AND "
                                                              "u.organisation = $2 ORDER BY s.created_at DESC NULLS LAST LIMIT 1",
                    target_identifier, organisation);
                tp_res = std::move(res_tmp);
            }
        }

        if (!tp_res.has_value() || tp_res->empty()) {
            CO_RETURN_ERROR(BackendError(BackendErrorKind::Database, "Target namespace not found"));
        }

        std::optional<std::string> display_name;
        std::optional<int64_t> session_id;
        if (t_scope == StorageScope::AutomatedServices) {
            const ServiceScopeRow row = sgrn::orm::fromRowByName<ServiceScopeRow>((*tp_res)[0]);
            t_ctx.owner_id = row.owner_id;
            display_name = row.display_name;
            session_id = row.session_id;
        } else {
            const UserScopeRow row = sgrn::orm::fromRowByName<UserScopeRow>((*tp_res)[0]);
            t_ctx.owner_id = row.owner_id;
            session_id = row.session_id;
        }
        if (display_name) {
            t_ctx.display_name = *display_name;
        }
        if (t_scope == StorageScope::AutomatedServices) {
            t_ctx.is_automated_service = true;
            t_ctx.t_automated_service_id = t_ctx.owner_id;
        } else {
            t_ctx.is_user = true;
            t_ctx.user_id = t_ctx.owner_id;
        }
        t_ctx.t_session_id = session_id.value_or(0);
        co_return t_ctx;
    } catch (const std::exception& e) {
        CO_RETURN_ERROR(BackendError(BackendErrorKind::Database, std::format("Database error during scope resolution: {}", e.what())));
    }
}

} // namespace helpers

} // namespace sgrn::datastore::services::storage
