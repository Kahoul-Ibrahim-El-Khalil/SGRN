// sgrn/lib/datastore/src/crypto/sqlite-key-provider.cpp
//
// SqliteKeyProvider: thread-safe, file-backed encryption key store.
// SECURITY CONTRACT:
//   - DEK bytes must NEVER appear in any log line, error message, or API response.
//   - Every code path that reads a DEK must zeroize it before returning on error.
//   - Only 'none' wrap_scheme is implemented; any unknown scheme fails closed.

#include <fmt/format.h>
#include <sgrn/datastore/crypto/sqlite-key-provider.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/utils/crypto/aead.hpp>
#include <sgrn/utils/crypto/dek.hpp>
#include <sgrn/utils/encoding.hpp>
#include <sgrn/utils/env.hpp>
#include <charconv>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <sqlite3.h>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace fs = std::filesystem;
using namespace sgrn::utils::crypto;

namespace sgrn::datastore::crypto
{

// ── RAII SQLite statement wrapper ────────────────────────────────────────────

namespace
{

struct StmtGuard {
    sqlite3_stmt* stmt{nullptr};
    ~StmtGuard() {
        if (stmt) {
            sqlite3_finalize(stmt);
        }
    }
};

std::string sqliteDiag(sqlite3* t_db, const char* t_what) {
    const int ext = sqlite3_extended_errcode(t_db);
    return fmt::format("{}: sqlite rc={} ({}): {}", t_what, ext, sqlite3_errstr(ext), sqlite3_errmsg(t_db));
}

static std::string generateUuidV4() {
    uint8_t b[16];
    if (RAND_bytes(b, 16) != 1) {
        return "";
    }
    b[6] = (b[6] & 0x0f) | 0x40;
    b[8] = (b[8] & 0x3f) | 0x80;
    std::ostringstream ss;
    ss << std::hex << std::setfill('0');
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            ss << '-';
        }
        ss << std::setw(2) << static_cast<int>(b[i]);
    }
    return ss.str();
}

} // namespace

// ── Permission and isolation checks ─────────────────────────────────────────

Result<void> verifyKeyDbPermissions(const std::string& t_db_path) {
    struct stat st{};
    if (::stat(t_db_path.c_str(), &st) != 0) {
        // File doesn't exist yet — will be created with correct mode in open().
        // Check parent directory permissions instead.
        fs::path dir = fs::path(t_db_path).parent_path();
        struct stat dst{};
        if (::stat(dir.c_str(), &dst) != 0) {
            // Directory doesn't exist yet either; creation happens in open().
            return {};
        }
        const int dir_perm = dst.st_mode & 0777;
        RETURN_ERROR_IF(dir_perm != 0700, "Key store directory permissions are too loose (must be 0700). Refusing to start.");
        return {};
    }

    const int file_perm = st.st_mode & 0777;
    RETURN_ERROR_IF(file_perm != 0600, "Key store file permissions are too loose (must be 0600). Refusing to start.");

    fs::path dir = fs::path(t_db_path).parent_path();
    struct stat dst{};
    if (::stat(dir.c_str(), &dst) == 0) {
        const int dir_perm = dst.st_mode & 0777;
        RETURN_ERROR_IF(dir_perm != 0700, "Key store directory permissions are too loose (must be 0700). Refusing to start.");
    }

    for (const char* suffix : {"-wal", "-shm"}) {
        struct stat sidecar{};
        const std::string sidecar_path = t_db_path + suffix;
        if (::stat(sidecar_path.c_str(), &sidecar) == 0) {
            RETURN_ERROR_IF((sidecar.st_mode & 0777) != 0600,
                fmt::format("Key store sidecar {} permissions are too loose (must be 0600). Refusing to start.", sidecar_path));
            RETURN_ERROR_IF(sidecar.st_uid != ::geteuid(),
                fmt::format("Key store sidecar {} is not owned by the service user. Refusing to start.", sidecar_path));
        }
    }

    return {};
}

Result<void> verifyKeyDbIsolation(
    const std::string& t_db_path, const std::string& t_garage_data_dir, const std::string& t_postgres_data_dir) {
    // Resolve to canonical absolute paths to prevent symlink tricks.
    std::error_code ec;
    fs::path canonical_db = fs::weakly_canonical(fs::path(t_db_path), ec);
    if (ec) {
        // If the file doesn't exist yet, check the parent.
        canonical_db = fs::weakly_canonical(fs::path(t_db_path).parent_path(), ec);
        if (ec) {
            return {}; // Cannot resolve — allow, permissions check is the gate.
        }
    }

    auto isUnder = [&](const std::string& dir) -> bool {
        if (dir.empty()) {
            return false;
        }
        fs::path canonical_dir = fs::weakly_canonical(fs::path(dir), ec);
        if (ec) {
            return false;
        }
        auto [dirIt, dbIt] = std::mismatch(canonical_dir.begin(), canonical_dir.end(), canonical_db.begin(), canonical_db.end());
        return dirIt == canonical_dir.end();
    };

    RETURN_ERROR_IF(isUnder(t_garage_data_dir), "Key store path must not be inside the Garage data directory. Refusing to start.");
    RETURN_ERROR_IF(isUnder(t_postgres_data_dir), "Key store path must not be inside the Postgres data directory. Refusing to start.");

    return {};
}

// ── KEK envelope helpers (AES-256-GCM via sgrn::utils::crypto) ───────────────

static std::optional<std::pair<Dek, std::string>> loadMasterKek() {
    auto parseKeyString = [](std::string_view sv) -> std::optional<Dek> {
        while (!sv.empty() && (sv.back() == '\n' || sv.back() == '\r' || sv.back() == ' ')) {
            sv.remove_suffix(1);
        }
        if (sv.size() == 32) {
            Result<Dek> r = Dek::fromBytes(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(sv.data()), 32));
            return r.hasValue() ? std::optional<Dek>(std::move(r.value())) : std::nullopt;
        }
        std::optional<std::vector<uint8_t>> bytes = sgrn::utils::encoding::fromHex(sv);
        if (!bytes || bytes->size() != 32) {
            return std::nullopt;
        }
        Result<Dek> r = Dek::fromBytes(*bytes);
        OPENSSL_cleanse(bytes->data(), bytes->size());
        return r.hasValue() ? std::optional<Dek>(std::move(r.value())) : std::nullopt;
    };

    if (const std::string hex_env = sgrn::utils::env::get("SGRN_KEK_HEX"); !hex_env.empty()) {
        if (std::optional<Dek> k = parseKeyString(hex_env)) {
            return std::make_pair(std::move(*k), std::string("env:SGRN_KEK_HEX"));
        }
        SGRN_ERROR("SqliteKeyProvider", "SGRN_KEK_HEX is set but invalid (expected 64 hex chars)");
        return std::nullopt;
    }
    if (const std::string file_env = sgrn::utils::env::get("SGRN_KEK_FILE"); !file_env.empty()) {
        std::ifstream ifs(file_env, std::ios::binary);
        if (!ifs) {
            SGRN_ERROR("SqliteKeyProvider", "Cannot open SGRN_KEK_FILE");
            return std::nullopt;
        }
        std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        std::optional<Dek> k = parseKeyString(raw);
        OPENSSL_cleanse(raw.data(), raw.size());
        if (k) {
            return std::make_pair(std::move(*k), std::string("file:SGRN_KEK_FILE"));
        }
        SGRN_ERROR("SqliteKeyProvider", "SGRN_KEK_FILE is invalid (expected 32 raw bytes or 64 hex chars)");
        return std::nullopt;
    }
    return std::nullopt;
}

static Result<std::vector<uint8_t>> wrapDekAes256Gcm(const Dek& t_dek, const Dek& t_kek) {
    // Format: 12-byte IV || 16-byte GCM tag || 32-byte ciphertext (60 bytes total)
    std::array<uint8_t, kNonceSize> nonce{};
    if (RAND_bytes(nonce.data(), static_cast<int>(nonce.size())) != 1) {
        return ::sgrn::Error("Key wrap RNG failed");
    }
    std::vector<uint8_t> ct;
    std::array<uint8_t, kTagSize> tag{};
    Result<void> enc = encryptChunkGcm(std::span<const uint8_t>(t_dek.data(), t_dek.size()), t_kek, nonce, {}, ct, tag);
    RETURN_ERROR_IF(enc.hasError(), enc.error());

    std::vector<uint8_t> out;
    out.reserve(kNonceSize + kTagSize + ct.size());
    out.insert(out.end(), nonce.begin(), nonce.end());
    out.insert(out.end(), tag.begin(), tag.end());
    out.insert(out.end(), ct.begin(), ct.end());
    return out;
}

static Result<Dek> unwrapDekAes256Gcm(std::span<const uint8_t> t_blob, const Dek& t_kek) {
    if (t_blob.size() != kNonceSize + kTagSize + 32) {
        return ::sgrn::Error("Key store: invalid wrapped DEK length");
    }
    std::vector<uint8_t> plain;
    Result<void> dec = decryptChunkGcm(
        t_blob.subspan(kNonceSize + kTagSize), t_kek, t_blob.subspan<0, kNonceSize>(), {}, t_blob.subspan<kNonceSize, kTagSize>(), plain);
    if (dec.hasError()) {
        if (!plain.empty())
            OPENSSL_cleanse(plain.data(), plain.size());
        return ::sgrn::Error("Key unwrap failed: KEK mismatch or tampered key record");
    }
    Result<Dek> dek_res = Dek::fromBytes(plain);
    OPENSSL_cleanse(plain.data(), plain.size());
    return dek_res;
}

// ── SqliteKeyProvider ────────────────────────────────────────────────────────

SqliteKeyProvider::SqliteKeyProvider(sqlite3* t_db, uint32_t t_default_chunk_size)
    : m_db(t_db)
    , m_default_chunk_size(t_default_chunk_size) {
}

SqliteKeyProvider::~SqliteKeyProvider() {
    if (m_db) {
        sqlite3_close_v2(m_db);
        m_db = nullptr;
    }
}

Result<void> SqliteKeyProvider::applyPragmas() {
    const char* pragmas[] = {
        "PRAGMA journal_mode=WAL;",
        "PRAGMA synchronous=FULL;",
        "PRAGMA secure_delete=ON;",
        "PRAGMA foreign_keys=ON;",
        "PRAGMA busy_timeout=5000;",
        nullptr,
    };
    for (const char** p = pragmas; *p; ++p) {
        RETURN_ERROR_IF(sqlite3_exec(m_db, *p, nullptr, nullptr, nullptr) != SQLITE_OK,
            fmt::format("Key store PRAGMA failed: {}", sqlite3_errmsg(m_db)));
    }
    return {};
}

Result<void> SqliteKeyProvider::ensureSchema() {
    const char* ddl = R"sql(
        CREATE TABLE IF NOT EXISTS file_keys (
            key_id      TEXT    PRIMARY KEY,
            file_id     INTEGER UNIQUE,
            object_key  TEXT    NOT NULL,
            dek         BLOB    NOT NULL,
            wrap_scheme TEXT    NOT NULL DEFAULT 'none',
            kek_ref     TEXT,
            algorithm   TEXT    NOT NULL DEFAULT 'AES-256-GCM',
            chunk_size  INTEGER NOT NULL,
            state       TEXT    NOT NULL DEFAULT 'pending'
                            CHECK (state IN ('pending','active','shredded')),
            created_at  INTEGER NOT NULL DEFAULT (unixepoch())
        ) STRICT;
        CREATE INDEX IF NOT EXISTS idx_file_keys_file_id ON file_keys (file_id) WHERE file_id IS NOT NULL;
        CREATE INDEX IF NOT EXISTS idx_file_keys_state   ON file_keys (state);
    )sql";

    RETURN_ERROR_IF(sqlite3_exec(m_db, ddl, nullptr, nullptr, nullptr) != SQLITE_OK,
        fmt::format("Key store schema init failed: {}", sqlite3_errmsg(m_db)));

    // Shredded keys retain their audit row, but no longer own a file.  Clearing
    // this association is required because file IDs can be reused after a
    // database restore/reset while file_keys.file_id is UNIQUE.
    RETURN_ERROR_IF(sqlite3_exec(m_db, "UPDATE file_keys SET file_id=NULL WHERE state='shredded'", nullptr, nullptr, nullptr) != SQLITE_OK,
        fmt::format("Key store shredded-key migration failed: {}", sqlite3_errmsg(m_db)));
    return {};
}

Result<std::unique_ptr<SqliteKeyProvider>> SqliteKeyProvider::open(const std::string& t_db_path, uint32_t t_chunk_size_bytes) {
    // Ensure the directory exists with mode 0700
    fs::path dir = fs::path(t_db_path).parent_path();
    std::error_code ec;
    fs::create_directories(dir, ec);
    RETURN_ERROR_IF(ec, fmt::format("Cannot create key store directory: {}", ec.message()));

    // Set directory to 0700
    if (::chmod(dir.c_str(), 0700) != 0) {
        SGRN_WARN("SqliteKeyProvider", "Could not set key store directory mode to 0700");
    }

    // Check permissions (fails if already exists with wrong mode)
    const Result<void> perm_res = verifyKeyDbPermissions(t_db_path);
    RETURN_ERROR_IF(perm_res.hasError(), perm_res.error());

    // Open database
    sqlite3* raw_db = nullptr;
    const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
    if (sqlite3_open_v2(t_db_path.c_str(), &raw_db, flags, nullptr) != SQLITE_OK) {
        const std::string msg = raw_db ? sqlite3_errmsg(raw_db) : "sqlite3_open failed";
        if (raw_db) {
            sqlite3_close_v2(raw_db);
        }
        return ::sgrn::Error(fmt::format("Cannot open key store: {}", msg));
    }

    // Set file permissions to 0600
    if (::chmod(t_db_path.c_str(), 0600) != 0) {
        SGRN_WARN("SqliteKeyProvider", "Could not set key store file mode to 0600");
    }
    // SQLite creates WAL/SHM lazily.  Keep the process umask restrictive so
    // those files cannot inherit world-readable permissions.
    ::umask(0077);

    auto provider = std::unique_ptr<SqliteKeyProvider>(new SqliteKeyProvider(raw_db, t_chunk_size_bytes));

    const Result<void> pragma_res = provider->applyPragmas();
    RETURN_ERROR_IF(pragma_res.hasError(), pragma_res.error());

    const Result<void> schema_res = provider->ensureSchema();
    RETURN_ERROR_IF(schema_res.hasError(), schema_res.error());

    return provider;
}

// ── createPending (with object_key) ─────────────────────────────────────────

Result<KeyRecord> SqliteKeyProvider::createPending(const std::string& t_object_key, const std::string& t_wrap_scheme) {
    RETURN_ERROR_IF(t_object_key.empty(), "SqliteKeyProvider::createPending requires an object_key");

    const std::optional<std::pair<Dek, std::string>> kek = loadMasterKek();
    std::string scheme = t_wrap_scheme.empty() ? (kek.has_value() ? "kek-aes256gcm" : "none") : t_wrap_scheme;
    RETURN_ERROR_IF(scheme != "none" && scheme != "kek-aes256gcm",
        fmt::format("Unsupported wrap_scheme '{}' — expected 'none' or 'kek-aes256gcm'", scheme));
    RETURN_ERROR_IF(scheme == "kek-aes256gcm" && !kek.has_value(),
        "wrap_scheme 'kek-aes256gcm' requested but no SGRN_KEK_HEX or SGRN_KEK_FILE is configured");

    // Generate DEK
    Result<Dek> dek_res = Dek::generate();
    RETURN_ERROR_IF(dek_res.hasError(), "DEK generation failed");

    std::vector<uint8_t> stored_blob;
    std::optional<std::string> kek_ref;
    if (scheme == "kek-aes256gcm") {
        Result<std::vector<uint8_t>> wrapped = wrapDekAes256Gcm(dek_res.value(), kek->first);
        RETURN_ERROR_IF(wrapped.hasError(), wrapped.error());
        stored_blob = std::move(wrapped.value());
        kek_ref = kek->second;
    } else {
        stored_blob.assign(dek_res.value().data(), dek_res.value().data() + dek_res.value().size());
    }

    std::string key_id = generateUuidV4();
    RETURN_ERROR_IF(key_id.empty(), "Failed to generate UUID for key_id");

    {
        std::lock_guard lock(m_mutex);
        StmtGuard sg;
        const char* sql = "INSERT INTO file_keys (key_id, object_key, dek, wrap_scheme, kek_ref, algorithm, chunk_size, state) "
                          "VALUES (?, ?, ?, ?, ?, 'AES-256-GCM', ?, 'pending')";
        RETURN_ERROR_IF(sqlite3_prepare_v2(m_db, sql, -1, &sg.stmt, nullptr) != SQLITE_OK, sqliteDiag(m_db, "Key store insert prepare"));
        sqlite3_bind_text(sg.stmt, 1, key_id.c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(sg.stmt, 2, t_object_key.c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_blob(sg.stmt, 3, stored_blob.data(), static_cast<int>(stored_blob.size()), SQLITE_STATIC);
        sqlite3_bind_text(sg.stmt, 4, scheme.c_str(), -1, SQLITE_STATIC);
        if (kek_ref.has_value()) {
            sqlite3_bind_text(sg.stmt, 5, kek_ref->c_str(), -1, SQLITE_STATIC);
        } else {
            sqlite3_bind_null(sg.stmt, 5);
        }
        sqlite3_bind_int(sg.stmt, 6, static_cast<int>(m_default_chunk_size));
        RETURN_ERROR_IF(sqlite3_step(sg.stmt) != SQLITE_DONE, sqliteDiag(m_db, "Key store insert"));
    }

    KeyRecord record;
    record.key_id = key_id;
    record.object_key = t_object_key;
    record.status = KeyStatus::PENDING;
    record.wrap_scheme = scheme;
    record.algorithm = "AES-256-GCM";
    record.chunk_size = m_default_chunk_size;
    record.dek = std::move(dek_res.value());
    record.created_at = std::chrono::system_clock::now();

    return record;
}

// ── activate ────────────────────────────────────────────────────────────────

Result<void> SqliteKeyProvider::activate(const std::string& t_key_id, const std::string& t_file_id) {
    RETURN_ERROR_IF(t_key_id.empty() || t_file_id.empty(), "key_id and file_id are required for activation");

    int64_t file_id_int = 0;
    const char* first = t_file_id.data();
    const char* last = first + t_file_id.size();
    auto [ptr, ec] = std::from_chars(first, last, file_id_int);
    RETURN_ERROR_IF(ec != std::errc{} || ptr != last, "Invalid file_id for key activation");

    std::lock_guard lock(m_mutex);
    StmtGuard sg;
    StmtGuard check;
    const char* lookup = "SELECT state, file_id FROM file_keys WHERE key_id=?";
    RETURN_ERROR_IF(sqlite3_prepare_v2(m_db, lookup, -1, &check.stmt, nullptr) != SQLITE_OK, sqliteDiag(m_db, "Key store activate lookup"));
    sqlite3_bind_text(check.stmt, 1, t_key_id.c_str(), -1, SQLITE_STATIC);
    const int lookup_rc = sqlite3_step(check.stmt);
    RETURN_ERROR_IF(lookup_rc == SQLITE_DONE, "Key not found");
    RETURN_ERROR_IF(lookup_rc != SQLITE_ROW, sqliteDiag(m_db, "Key store activate lookup step"));
    const std::string state = reinterpret_cast<const char*>(sqlite3_column_text(check.stmt, 0));
    if (state == "active" && sqlite3_column_type(check.stmt, 1) != SQLITE_NULL && sqlite3_column_int64(check.stmt, 1) == file_id_int)
        return {};
    RETURN_ERROR_IF(state != "pending", fmt::format("Key is '{}', only a pending key can be activated", state));

    const char* sql = "UPDATE file_keys SET state='active', file_id=? "
                      "WHERE key_id=? AND state='pending'";
    RETURN_ERROR_IF(sqlite3_prepare_v2(m_db, sql, -1, &sg.stmt, nullptr) != SQLITE_OK, sqliteDiag(m_db, "Key store activate prepare"));

    sqlite3_bind_int64(sg.stmt, 1, file_id_int);
    sqlite3_bind_text(sg.stmt, 2, t_key_id.c_str(), -1, SQLITE_STATIC);

    int rc = sqlite3_step(sg.stmt);
    if ((rc & 0xFF) == SQLITE_CONSTRAINT) {
        // A file ID can be reused after the PostgreSQL database is restored or
        // its sequence is reset.  In that case an older active key may still
        // own the numeric ID in this durable key store.  The caller has just
        // associated this file with t_key_id, so the old association is stale:
        // cryptographically shred it, release the UNIQUE value, and retry.
        StmtGuard owner_lookup;
        const char* owner_sql = "SELECT key_id, state FROM file_keys WHERE file_id=?";
        RETURN_ERROR_IF(sqlite3_prepare_v2(m_db, owner_sql, -1, &owner_lookup.stmt, nullptr) != SQLITE_OK,
            sqliteDiag(m_db, "Key store activate owner lookup prepare"));
        sqlite3_bind_int64(owner_lookup.stmt, 1, file_id_int);
        const int owner_rc = sqlite3_step(owner_lookup.stmt);
        RETURN_ERROR_IF(owner_rc != SQLITE_ROW, sqliteDiag(m_db, "Key store activate owner lookup"));
        const char* owner_key_text = reinterpret_cast<const char*>(sqlite3_column_text(owner_lookup.stmt, 0));
        const char* owner_state_text = reinterpret_cast<const char*>(sqlite3_column_text(owner_lookup.stmt, 1));
        const std::string owner_key = owner_key_text ? owner_key_text : "";
        const std::string owner_state = owner_state_text ? owner_state_text : "";
        RETURN_ERROR_IF(owner_key.empty() || owner_key == t_key_id, "Key store activate found an invalid existing file-key association");
        RETURN_ERROR_IF(owner_state != "active" && owner_state != "shredded",
            fmt::format("Key store activate found file_id {} owned by a {} key", file_id_int, owner_state));

        if (owner_state == "active") {
            std::array<uint8_t, 32> zeros{};
            OPENSSL_cleanse(zeros.data(), zeros.size());
            StmtGuard shred_old;
            const char* shred_sql = "UPDATE file_keys SET dek=?, state='shredded', file_id=NULL WHERE key_id=? AND state='active'";
            RETURN_ERROR_IF(sqlite3_prepare_v2(m_db, shred_sql, -1, &shred_old.stmt, nullptr) != SQLITE_OK,
                sqliteDiag(m_db, "Key store activate stale-key shred prepare"));
            sqlite3_bind_blob(shred_old.stmt, 1, zeros.data(), static_cast<int>(zeros.size()), SQLITE_STATIC);
            sqlite3_bind_text(shred_old.stmt, 2, owner_key.c_str(), -1, SQLITE_STATIC);
            RETURN_ERROR_IF(sqlite3_step(shred_old.stmt) != SQLITE_DONE || sqlite3_changes(m_db) != 1,
                sqliteDiag(m_db, "Key store activate stale-key shred"));
        } else {
            StmtGuard clear_shredded;
            const char* clear_sql = "UPDATE file_keys SET file_id=NULL WHERE key_id=? AND state='shredded'";
            RETURN_ERROR_IF(sqlite3_prepare_v2(m_db, clear_sql, -1, &clear_shredded.stmt, nullptr) != SQLITE_OK,
                sqliteDiag(m_db, "Key store activate shredded-key clear prepare"));
            sqlite3_bind_text(clear_shredded.stmt, 1, owner_key.c_str(), -1, SQLITE_STATIC);
            RETURN_ERROR_IF(sqlite3_step(clear_shredded.stmt) != SQLITE_DONE || sqlite3_changes(m_db) != 1,
                sqliteDiag(m_db, "Key store activate shredded-key clear"));
        }

        StmtGuard retry;
        RETURN_ERROR_IF(
            sqlite3_prepare_v2(m_db, sql, -1, &retry.stmt, nullptr) != SQLITE_OK, sqliteDiag(m_db, "Key store activate retry prepare"));
        sqlite3_bind_int64(retry.stmt, 1, file_id_int);
        sqlite3_bind_text(retry.stmt, 2, t_key_id.c_str(), -1, SQLITE_STATIC);
        rc = sqlite3_step(retry.stmt);
    }
    RETURN_ERROR_IF(rc != SQLITE_DONE, sqliteDiag(m_db, "Key store activate step"));
    RETURN_ERROR_IF(sqlite3_changes(m_db) == 0, "Key not found or already activated/shredded");

    return {};
}

// ── get ──────────────────────────────────────────────────────────────────────

Result<KeyRecord> SqliteKeyProvider::get(const std::string& t_key_id) {
    RETURN_ERROR_IF(t_key_id.empty(), "key_id is required");
    std::lock_guard lock(m_mutex);

    StmtGuard sg;
    const char* sql = "SELECT dek, wrap_scheme, algorithm, chunk_size, state, file_id, object_key, created_at "
                      "FROM file_keys WHERE key_id=?";
    RETURN_ERROR_IF(sqlite3_prepare_v2(m_db, sql, -1, &sg.stmt, nullptr) != SQLITE_OK, "Key store get prepare failed");

    sqlite3_bind_text(sg.stmt, 1, t_key_id.c_str(), -1, SQLITE_STATIC);

    const int rc = sqlite3_step(sg.stmt);
    RETURN_ERROR_IF(rc == SQLITE_DONE, "Key not found");
    RETURN_ERROR_IF(rc != SQLITE_ROW, "Key store get failed");

    const std::string state = reinterpret_cast<const char*>(sqlite3_column_text(sg.stmt, 4));
    RETURN_ERROR_IF(state == "shredded", "Key is shredded and unrecoverable");

    const std::string scheme = reinterpret_cast<const char*>(sqlite3_column_text(sg.stmt, 1));
    // Fail closed on unknown wrap schemes — NEVER expose raw bytes of a wrapped key.
    RETURN_ERROR_IF(scheme != "none" && scheme != "kek-aes256gcm", fmt::format("Unsupported wrap_scheme '{}' — cannot unwrap key", scheme));

    const void* blob = sqlite3_column_blob(sg.stmt, 0);
    const int blob_len = sqlite3_column_bytes(sg.stmt, 0);
    RETURN_ERROR_IF(blob == nullptr || blob_len <= 0, "Key store: empty DEK blob");

    Result<Dek> dek_res = ::sgrn::Error("Uninitialized DEK");
    if (scheme == "kek-aes256gcm") {
        const std::optional<std::pair<Dek, std::string>> kek = loadMasterKek();
        RETURN_ERROR_IF(!kek.has_value(), "Key store: key is wrapped with 'kek-aes256gcm' but no Master KEK is configured");
        dek_res =
            unwrapDekAes256Gcm(std::span<const uint8_t>(static_cast<const uint8_t*>(blob), static_cast<size_t>(blob_len)), kek->first);
    } else {
        RETURN_ERROR_IF(blob_len != 32, "Key store: invalid DEK length (expected 32 bytes)");
        dek_res = Dek::fromBytes(std::span<const uint8_t>(static_cast<const uint8_t*>(blob), static_cast<size_t>(blob_len)));
    }
    RETURN_ERROR_IF(dek_res.hasError(), dek_res.error());

    KeyRecord record;
    record.key_id = t_key_id;
    record.wrap_scheme = scheme;
    record.algorithm = reinterpret_cast<const char*>(sqlite3_column_text(sg.stmt, 2));
    record.chunk_size = static_cast<uint32_t>(sqlite3_column_int(sg.stmt, 3));
    record.dek = std::move(dek_res.value());
    record.object_key = reinterpret_cast<const char*>(sqlite3_column_text(sg.stmt, 6));

    if (sqlite3_column_type(sg.stmt, 5) != SQLITE_NULL) {
        record.file_id = std::to_string(sqlite3_column_int64(sg.stmt, 5));
    }

    if (state == "active") {
        record.status = KeyStatus::ACTIVE;
    } else {
        record.status = KeyStatus::PENDING;
    }

    return record;
}

// ── shred ────────────────────────────────────────────────────────────────────

Result<void> SqliteKeyProvider::shred(const std::string& t_key_id) {
    RETURN_ERROR_IF(t_key_id.empty(), "key_id is required for shredding");
    std::lock_guard lock(m_mutex);

    // Zeroise the dek column in-place, then mark shredded.
    // secure_delete=ON means SQLite will overwrite freed pages.
    std::array<uint8_t, 32> zeros{};
    OPENSSL_cleanse(zeros.data(), zeros.size());

    StmtGuard sg;
    const char* sql = "UPDATE file_keys SET dek=?, state='shredded', file_id=NULL WHERE key_id=? AND state!='shredded'";
    RETURN_ERROR_IF(sqlite3_prepare_v2(m_db, sql, -1, &sg.stmt, nullptr) != SQLITE_OK, "Key store shred prepare failed");

    sqlite3_bind_blob(sg.stmt, 1, zeros.data(), static_cast<int>(zeros.size()), SQLITE_STATIC);
    sqlite3_bind_text(sg.stmt, 2, t_key_id.c_str(), -1, SQLITE_STATIC);

    RETURN_ERROR_IF(sqlite3_step(sg.stmt) != SQLITE_DONE, sqliteDiag(m_db, "Key store shred update"));

    // Checkpoint to ensure the zeroed bytes are flushed to disk.
    sqlite3_exec(m_db, "PRAGMA wal_checkpoint(FULL);", nullptr, nullptr, nullptr);

    return {};
}

// ── listForReconcile ─────────────────────────────────────────────────────────

Result<std::vector<KeyRecord>> SqliteKeyProvider::listForReconcile() {
    std::lock_guard lock(m_mutex);
    StmtGuard sg;
    const char* sql = "SELECT key_id, file_id, object_key, wrap_scheme, algorithm, chunk_size, state, created_at "
                      "FROM file_keys ORDER BY created_at ASC";
    RETURN_ERROR_IF(sqlite3_prepare_v2(m_db, sql, -1, &sg.stmt, nullptr) != SQLITE_OK, "Key store list prepare failed");

    std::vector<KeyRecord> out;
    while (sqlite3_step(sg.stmt) == SQLITE_ROW) {
        KeyRecord r;
        r.key_id = reinterpret_cast<const char*>(sqlite3_column_text(sg.stmt, 0));
        if (sqlite3_column_type(sg.stmt, 1) != SQLITE_NULL) {
            r.file_id = std::to_string(sqlite3_column_int64(sg.stmt, 1));
        }
        r.object_key = reinterpret_cast<const char*>(sqlite3_column_text(sg.stmt, 2));
        r.wrap_scheme = reinterpret_cast<const char*>(sqlite3_column_text(sg.stmt, 3));
        r.algorithm = reinterpret_cast<const char*>(sqlite3_column_text(sg.stmt, 4));
        r.chunk_size = static_cast<uint32_t>(sqlite3_column_int(sg.stmt, 5));

        const std::string state = reinterpret_cast<const char*>(sqlite3_column_text(sg.stmt, 6));
        if (state == "pending") {
            r.status = KeyStatus::PENDING;
        } else if (state == "active") {
            r.status = KeyStatus::ACTIVE;
        } else {
            r.status = KeyStatus::SHREDDED;
        }

        // DEK is NOT returned in reconcile listing.
        // r.dek remains default-constructed (invalid).

        out.push_back(std::move(r));
    }

    return out;
}

// ── getChunkSize ─────────────────────────────────────────────────────────────

Result<uint32_t> SqliteKeyProvider::getChunkSize(const std::string& t_key_id) {
    std::lock_guard lock(m_mutex);
    StmtGuard sg;
    const char* sql = "SELECT chunk_size FROM file_keys WHERE key_id=?";
    RETURN_ERROR_IF(sqlite3_prepare_v2(m_db, sql, -1, &sg.stmt, nullptr) != SQLITE_OK, "Key store chunk_size query failed");
    sqlite3_bind_text(sg.stmt, 1, t_key_id.c_str(), -1, SQLITE_STATIC);

    RETURN_ERROR_IF(sqlite3_step(sg.stmt) != SQLITE_ROW, "Key not found");
    return static_cast<uint32_t>(sqlite3_column_int(sg.stmt, 0));
}

} // namespace sgrn::datastore::crypto
