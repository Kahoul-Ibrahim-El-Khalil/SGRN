// sgrn/lib/datastore/src/bootstrap/backup.cpp
//
// `--backup-db`, `--backup-garage` and `--verify-backup` — definitions for
// include/sgrn/datastore/bootstrap/backup.hpp. Everything not declared in
// that header (S3 session, DB context, manifest helpers) is file-local.

#include <sgrn/datastore/bootstrap/backup.hpp>

#include <drogon/drogon.h>
#include <drogon/orm/DbClient.h>
#include <fmt/core.h>
#include <sgrn/Result.hpp>
#include <sgrn/datastore/bootstrap/secrets.hpp> // resolveEnvPlaceholderKey
#include <sgrn/datastore/core/orm-glaze.hpp>
#include <sgrn/datastore/crypto/sqlite-key-provider.hpp>
#include <sgrn/datastore/plugins/aws/NativeS3Client.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/utils/env.hpp>
#include <sgrn/utils/hashing.hpp> // computeSha512File
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sqlite3.h>
#include <string>
#include <sys/stat.h>
#include <system_error>
#include <trantor/net/EventLoopThread.h>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sgrn::datastore::bootstrap::backup
{

// The sgrn::utils re-exports used below (utcStamp, formatBytes,
// jsonEscapeInto, machineName, ProgressMeter, Sha512Stream, TarWriter,
// ensureOwnerOnlyPerms, …) come from the header.

namespace
{

struct BackupFileRow {
    int64_t id{0};
    std::string name;
    std::optional<std::string> key_id;
    bool is_encrypted{false};
};

/// psql/pg_dump live next to each other: check /usr/bin first (distro- and
/// PG-version-agnostic via pg_wrapper on Debian/Ubuntu or direct binary on
/// Fedora/Arch), then fall back to SGRN_DEPLOYMENT_ENV/bin or PATH.
std::string deploymentBinPrefix() {
    {
        std::error_code ec;
        if (fs::exists("/usr/bin/pg_dump", ec))
            return "/usr/bin/";
    }
    // Legacy / custom prefix: honour SGRN_DEPLOYMENT_ENV if set to a non-system prefix.
    const std::string deployment_env = sgrn::utils::env::get("SGRN_DEPLOYMENT_ENV", "");
    if (!deployment_env.empty() && deployment_env.find("$ENV{") == std::string::npos) {
        const fs::path bin = fs::path(deployment_env) / "bin";
        std::error_code ec;
        if (fs::exists(bin, ec)) {
            return (bin / "").string(); // trailing slash by convention
        }
    }
    return {};
}

int discardArtifact(const fs::path& t_tmp) {
    std::error_code ec;
    fs::remove(t_tmp, ec);
    return 1;
}

// ---------------------------------------------------------------------------
// shared DB context (counts + object catalog); read-only superuser peer auth
// ---------------------------------------------------------------------------

struct DbContext {
    std::string host;
    std::string port;
    std::string db;
    std::string superuser;
    std::string conn;
};

Result<void, std::string> loadEnvFile(const fs::path& t_env_path) {
    return sgrn::utils::env::loadFile(t_env_path);
}

std::string envOrDefault(const char* t_key, const std::string& t_default) {
    return sgrn::utils::env::get(t_key, t_default);
}

DbContext connectDbContext(const std::string& t_base_dir) {
    namespace fs = std::filesystem;
    const fs::path env_path = fs::path(t_base_dir) / ".env";
    if (fs::exists(env_path)) {
        if (const Result<void, std::string> env_result = loadEnvFile(env_path); env_result.hasError()) {
            SGRN_ERROR("DatastoreBackup", "Failed to load .env: {}", env_result.error());
        }
        resolveEnvPlaceholderKey(env_path, "SGRN_DEPLOYMENT_ENV");
    } else {
        SGRN_WARN("DatastoreBackup", "Configuration file .env not found at {}. Using environment variables.", env_path.string());
    }

    DbContext ctx;
    ctx.host = envOrDefault("POSTGRES_HOST", envOrDefault("PGHOST", "127.0.0.1"));
    ctx.port = envOrDefault("POSTGRES_PORT", envOrDefault("PGPORT", "5432"));
    ctx.db = envOrDefault("POSTGRES_DB", envOrDefault("PGDATABASE", "sgrn"));
    ctx.superuser = envOrDefault("POSTGRES_SUPERUSER", envOrDefault("PGUSER", "postgres"));
    ctx.conn = fmt::format("host={} port={} dbname={} user={}", ctx.host, ctx.port, ctx.db, ctx.superuser);
    if (const char* su_pass = ::getenv("POSTGRES_SUPERUSER_PASSWORD"); su_pass != nullptr) {
        ctx.conn += fmt::format(" password={}", su_pass);
    } else if (const char* pg_pass = ::getenv("PGPASSWORD"); pg_pass != nullptr) {
        ctx.conn += fmt::format(" password={}", pg_pass);
    }
    return ctx;
}

long long scalarCount(drogon::orm::DbClient& t_client, const std::string& t_sql) {
    try {
        const drogon::orm::Result result = t_client.execSqlSync(t_sql);
        return result.empty() ? 0 : result[0][0].template as<long long>();
    } catch (const std::exception& e) {
        SGRN_WARN("DatastoreBackup", "Count query failed ({}): {}", t_sql.substr(0, 40), e.what());
        return -1;
    }
}

/// findLatestFile wrapper: newest archive of t_suffix inside t_dir.
fs::path findLatestArchive(const fs::path& t_dir, const std::string& t_suffix) {
    return sgrn::utils::filesystem::findLatestFile(t_dir, t_suffix);
}

// ---------------------------------------------------------------------------
// AWS helper: synchronous GetObject straight into a writer + digester.
// ---------------------------------------------------------------------------

struct S3FetchResult {
    bool ok = false;
    int http_status = 0;
    std::string sha512_hex;
    std::uint64_t bytes = 0;
    std::string error;
};

class S3Session {
public:
    S3Session() {
        const std::string endpoint = sgrn::utils::env::get("GARAGE_S3_ENDPOINT", "");
        const std::string region = sgrn::utils::env::get("GARAGE_REGION", "us-east-1");
        const std::string access = sgrn::utils::env::get("GARAGE_ACCESS_KEY", "");
        const std::string secret = sgrn::utils::env::get("GARAGE_SECRET_KEY", "");
        if (access.empty() || secret.empty() || endpoint.empty() || endpoint.find("$ENV{") != std::string::npos) {
            ready_ = false;
            error_ = "GARAGE_S3_ENDPOINT / GARAGE_ACCESS_KEY / GARAGE_SECRET_KEY missing or unresolved in .env — run --init first";
            return;
        }

        client_ = std::make_shared<sgrn::datastore::plugins::aws::NativeS3Client>(endpoint, region, access, secret);
        ready_ = true;
    }
    ~S3Session() {
        client_.reset();
    }
    S3Session(const S3Session&) = delete;
    S3Session& operator=(const S3Session&) = delete;

    bool ready() const {
        return ready_;
    }
    const std::string& error() const {
        return error_;
    }

    /// GET (bucket,key) streaming into t_out + inline sha512.
    S3FetchResult get(const std::string& t_bucket, const std::string& t_key, std::ofstream& t_out) {
        S3FetchResult res;
        if (!ready()) {
            res.error = error_;
            return res;
        }
        const sgrn::datastore::plugins::aws::S3Response resp = client_->performRequest(drogon::Get, t_bucket, t_key);
        if (!resp.isSuccess()) {
            res.http_status = resp.status;
            res.error = resp.error_message;
            return res;
        }
        res.http_status = 200;
        if (!resp.body.empty()) {
            t_out.write(resp.body.data(), static_cast<std::streamsize>(resp.body.size()));
            Sha512Stream hasher;
            hasher.update(resp.body.data(), resp.body.size());
            res.bytes = resp.body.size();
            res.sha512_hex = hasher.hex();
        } else {
            Sha512Stream hasher;
            res.sha512_hex = hasher.hex();
        }
        if (!t_out) {
            res.error = "backup tar write failed (disk full?)";
            return res;
        }
        res.ok = true;
        return res;
    }

private:
    std::shared_ptr<sgrn::datastore::plugins::aws::NativeS3Client> client_;
    bool ready_ = false;
    std::string error_;
};

// --verify-backup : archive member walk against the PostgreSQL catalog.
int verifyTarArchiveAgainstDb(const std::string& t_base_dir, const fs::path& t_tar_path) {
    if (!fs::exists(t_tar_path)) {
        fmt::print(stderr, "error: archive '{}' does not exist\n", t_tar_path.string());
        return 1;
    }
    const DbContext ctx = connectDbContext(t_base_dir);
    trantor::EventLoopThread loop_thread;
    loop_thread.run();
    const drogon::orm::DbClientPtr client = drogon::orm::DbClient::newPgClient(ctx.conn, 1, loop_thread.getLoop());

    struct CatalogEntry {
        std::string sha512;
        std::int64_t size = 0;
    };
    std::unordered_map<std::string, CatalogEntry> db_objects;
    std::uintmax_t db_total_bytes = 0;
    try {
        const drogon::orm::Result result = client->execSqlSync("SELECT bucket, key, sha512, size FROM storage.objects");
        for (const drogon::orm::Row& row : result) {
            const std::string b = row["bucket"].template as<std::string>();
            const std::string k = row["key"].template as<std::string>();
            std::string s = row["sha512"].template as<std::string>();
            while (!s.empty() && s.back() == ' ') {
                s.pop_back();
            }
            const std::int64_t sz = row["size"].template as<std::int64_t>();
            if (sz > 0) {
                db_total_bytes += static_cast<std::uintmax_t>(sz);
            }
            db_objects[b + "/" + k] = {s, sz};
        }
    } catch (const std::exception& e) {
        fmt::print(stderr, "error: cannot read storage.objects from database: {}\n", e.what());
        return 1;
    }

    std::ifstream in(t_tar_path, std::ios::binary);
    if (!in) {
        fmt::print(stderr, "error: cannot open {}\n", t_tar_path.string());
        return 1;
    }

    fmt::print("Verifying archive '{}' against PostgreSQL ({}:{}/{} - {} catalog objects, ~{})\n", t_tar_path.filename().string(), ctx.host,
        ctx.port, ctx.db, db_objects.size(), formatBytes(db_total_bytes));

    std::array<char, 512> h{};
    std::string pending_long_name;
    size_t tar_count = 0, matched = 0, mismatched = 0, uncataloged = 0;
    std::uintmax_t tar_bytes = 0;
    std::unordered_set<std::string> seen_members;
    std::vector<std::string> mismatch_details;

    const std::uintmax_t archive_size = fs::file_size(t_tar_path);
    ProgressMeter meter(db_objects.size(), archive_size);

    while (in.read(h.data(), 512)) {
        if (h[0] == '\0') {
            break;
        }
        char size_buf[13] = {};
        std::memcpy(size_buf, h.data() + 124, 11);
        const std::uintmax_t fsize = std::strtoull(size_buf, nullptr, 8);
        const char typeflag = h[156];

        if (typeflag == 'L') {
            std::string lname;
            lname.resize(fsize);
            in.read(lname.data(), static_cast<std::streamsize>(fsize));
            while (!lname.empty() && lname.back() == '\0') {
                lname.pop_back();
            }
            pending_long_name = lname;
            const size_t pad = (512 - (fsize % 512)) % 512;
            if (pad > 0) {
                in.seekg(static_cast<std::streamoff>(pad), std::ios::cur);
            }
            continue;
        }

        if (typeflag == '0' || typeflag == '\0') {
            std::string member;
            if (!pending_long_name.empty()) {
                member = pending_long_name;
                pending_long_name.clear();
            } else {
                size_t name_len = 0;
                while (name_len < 100 && h[name_len] != '\0') {
                    ++name_len;
                }
                const std::string name(h.data(), name_len);

                size_t prefix_len = 0;
                while (prefix_len < 155 && h[329 + prefix_len] != '\0') {
                    ++prefix_len;
                }
                const std::string prefix(h.data() + 329, prefix_len);
                member = prefix.empty() ? name : prefix + "/" + name;
            }

            Sha512Stream hasher;
            std::uintmax_t remain = fsize;
            std::array<char, 64 * 1024> chunk{};
            while (remain > 0) {
                const size_t want = static_cast<size_t>(std::min<std::uintmax_t>(remain, chunk.size()));
                in.read(chunk.data(), static_cast<std::streamsize>(want));
                hasher.update(chunk.data(), want);
                remain -= want;
            }
            const size_t pad = (512 - (fsize % 512)) % 512;
            if (pad > 0) {
                in.seekg(static_cast<std::streamoff>(pad), std::ios::cur);
            }

            const std::string hex = hasher.hex();
            seen_members.insert(member);
            ++tar_count;
            tar_bytes += fsize;

            meter.update(tar_count, static_cast<std::uintmax_t>(in.tellg()));

            const std::unordered_map<std::string, CatalogEntry>::const_iterator it = db_objects.find(member);
            if (it == db_objects.end()) {
                ++uncataloged;
            } else {
                if (it->second.sha512 == hex && it->second.size == static_cast<std::int64_t>(fsize)) {
                    ++matched;
                } else {
                    ++mismatched;
                    if (mismatch_details.size() < 10) {
                        mismatch_details.push_back(
                            fmt::format("{} (tar sha: {}..., db sha: {}...)", member, hex.substr(0, 10), it->second.sha512.substr(0, 10)));
                    }
                }
            }
        } else {
            const size_t pad = (512 - (fsize % 512)) % 512;
            in.seekg(static_cast<std::streamoff>(fsize + pad), std::ios::cur);
        }
    }
    meter.finish(tar_count, tar_bytes);

    std::vector<std::string> missing_in_archive;
    for (const auto& [db_path, _] : db_objects) {
        if (seen_members.find(db_path) == seen_members.end()) {
            if (missing_in_archive.size() < 10) {
                missing_in_archive.push_back(db_path);
            }
        }
    }
    const size_t missing_count = db_objects.size() > matched ? db_objects.size() - matched : 0;
    const bool is_ok = (missing_in_archive.empty() && mismatched == 0 && matched == db_objects.size());

    fmt::print("\n━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\n");
    if (is_ok) {
        fmt::print("  ✓ ARCHIVE & DATABASE CONSISTENCY 100% VERIFIED\n");
        fmt::print("    • Database catalog objects  : {}\n", db_objects.size());
        fmt::print("    • Tar archive objects       : {} ({})\n", tar_count, formatBytes(tar_bytes));
        fmt::print("    • Verified SHA-512 matches  : {} / {} (100%)\n", matched, db_objects.size());
        fmt::print("    • Missing in archive        : 0\n");
        fmt::print("    • Corrupt / mismatched      : 0\n");
        if (uncataloged > 0) {
            fmt::print("    • Uncataloged extra in tar  : {}\n", uncataloged);
        }
    } else {
        fmt::print("  ✗ CONSISTENCY CHECK FAILED: archive does not match database!\n");
        fmt::print("    • Database catalog objects  : {}\n", db_objects.size());
        fmt::print("    • Tar archive objects       : {}\n", tar_count);
        fmt::print("    • Verified matches          : {}\n", matched);
        if (!missing_in_archive.empty()) {
            fmt::print("    • Missing in archive        : {} (sample below)\n", missing_count);
            for (const std::string& m : missing_in_archive) {
                fmt::print(stderr, "        - {}\n", m);
            }
        }
        if (mismatched > 0) {
            fmt::print("    • SHA-512 mismatches        : {}\n", mismatched);
            for (const std::string& m : mismatch_details) {
                fmt::print(stderr, "        - {}\n", m);
            }
        }
    }
    fmt::print("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\n\n");
    return is_ok ? 0 : 1;
}

} // namespace

// ---------------------------------------------------------------------------
// atomic-artifact primitives
// ---------------------------------------------------------------------------

fs::path prepareBackupDir(const std::string& t_base_dir) {
    const fs::path backup_dir = fs::path(t_base_dir) / "backup";
    fs::create_directories(backup_dir);
    // Orphan .tmp files from an interrupted run are garbage; clean them so
    // nothing half-built can ever be mistaken for an artifact.
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::directory_iterator(backup_dir, ec)) {
        const std::string name = entry.path().filename().string();
        if (!ec && name.find(".tmp") != std::string::npos && entry.is_regular_file(ec)) {
            fs::remove(entry.path());
        }
    }
    return backup_dir;
}

bool publishArtifact(const fs::path& t_tmp, const fs::path& t_final) {
    std::error_code ec;
    fs::rename(t_tmp, t_final, ec);
    if (ec) {
        fmt::print(stderr, "error: could not promote {} -> {} ({})\n", t_tmp.string(), t_final.string(), ec.message());
        return false;
    }
    ensureOwnerOnlyPerms(t_final);
    return true;
}

// ---------------------------------------------------------------------------
// --backup-db : pg_dump -Fc -Z9, atomic, verified, manifest
// ---------------------------------------------------------------------------

int backupDatabase(const std::string& t_base_dir) {
    const DbContext ctx = connectDbContext(t_base_dir);
    const fs::path backup_dir = prepareBackupDir(t_base_dir);
    const std::string stamp = utcStamp("%Y%m%dT%H%M%SZ");

    // Catalog counts for the manifest — restore reconciles against these.
    trantor::EventLoopThread loop_thread;
    loop_thread.run();
    const drogon::orm::DbClientPtr client = drogon::orm::DbClient::newPgClient(ctx.conn, 1, loop_thread.getLoop());
    const long long users = scalarCount(*client, "SELECT count(*) FROM core.users");
    const long long files = scalarCount(*client, "SELECT count(*) FROM storage.files");
    const long long objects = scalarCount(*client, "SELECT count(*) FROM storage.objects");
    long long objects_bytes = scalarCount(*client, "SELECT COALESCE(sum(size),0) FROM storage.objects");
    if (objects_bytes < 0) {
        objects_bytes = 0;
    }

    const std::string tmp_name = fmt::format(".sgrn-pg-{}.{}.tmp", stamp, ::getpid());
    const fs::path tmp = backup_dir / tmp_name;

    fmt::print("Backing up PostgreSQL {}:{}/{}\n", ctx.host, ctx.port, ctx.db);
    fmt::print("  catalog snapshot: {} users, {} files, {} objects (~{} bytes referenced)\n", users, files, objects, objects_bytes);
    fmt::print("  hint: consistent point-in-time requires the datastore stopped\n");

    std::string env_prefix;
    if (const char* su_pass = ::getenv("POSTGRES_SUPERUSER_PASSWORD"); su_pass != nullptr) {
        env_prefix = fmt::format("PGPASSWORD='{}' ", su_pass);
    }
    const std::string cmd = fmt::format("{}{}pg_dump -h {} -p {} -U {} -d {} -Fc -Z9 -f {}", env_prefix, deploymentBinPrefix(), ctx.host,
        ctx.port, ctx.superuser, ctx.db, tmp.string());
    const std::chrono::steady_clock::time_point dump_start = std::chrono::steady_clock::now();
    const int rc = std::system(cmd.c_str());
    if (rc != 0) {
        fmt::print(stderr, "error: pg_dump failed (exit {})\n", rc);
        return discardArtifact(tmp);
    }
    const double dump_sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - dump_start).count();
    fmt::print("  pg_dump finished in {:.2f}s\n", dump_sec);

    // Pg_restore sanity: the artifact must at least present a coherent TOC.
    const std::string verify_cmd = fmt::format("{}pg_restore --list {} > /dev/null 2>&1", deploymentBinPrefix(), tmp.string());
    if (std::system(verify_cmd.c_str()) != 0) {
        fmt::print(stderr, "error: dump did not produce a loadable pg_restore TOC; artifact discarded\n");
        return discardArtifact(tmp);
    }

    std::string arch = "n/a";
    if (const Result<std::string> digest = sgrn::utils::computeSha512File(tmp, sgrn::utils::HashEncoding::base64url); digest.hasValue()) {
        arch = digest.value();
    }
    const std::string artifact = fmt::format("sgrn-bck-{}.pg", stamp);
    const fs::path final_path = backup_dir / artifact;
    if (!publishArtifact(tmp, final_path)) {
        return 1;
    }

    // Manifest: written after promotion so a manifest never describes an
    // artifact that is not yet visible.
    std::error_code size_ec;
    const std::uintmax_t bytes = fs::file_size(final_path, size_ec);
    std::string manifest = "{\n";
    auto field = [&manifest](const std::string& k, const std::string& v, bool last = false, bool quoted = true) {
        manifest += "  \"" + k + "\": ";
        if (quoted) {
            manifest += "\"";
            jsonEscapeInto(manifest, v);
            manifest += "\"";
        } else {
            manifest += v;
        }
        manifest += last ? "\n" : ",\n";
    };
    field("kind", "database");
    field("artifact", artifact);
    field("created_utc", utcStamp("%Y-%m-%dT%H:%M:%SZ"));
    field("source_host", machineName());
    field("postgres_host", ctx.host);
    field("postgres_port", ctx.port);
    field("postgres_db", ctx.db);
    field("pg_dump", "-Fc -Z9 (pg_restore --clean to restore)");
    field("bytes", std::to_string(bytes), false, false);
    field("sha512", arch);
    field("users", std::to_string(users), false, false);
    field("files", std::to_string(files), false, false);
    field("objects", std::to_string(objects), false, false);
    field("objects_bytes", std::to_string(objects_bytes), true, false);
    manifest += "}\n";

    const fs::path manifest_path = backup_dir / (artifact + ".manifest.json");
    {
        std::ofstream out(manifest_path, std::ios::trunc);
        out << manifest;
    }
    ensureOwnerOnlyPerms(manifest_path);

    fmt::print("  artifact: {}\n  sha512: {}\n  manifest: {}\n\n", final_path.string(), arch, manifest_path.string());
    SGRN_INFO("DatastoreBackup", "Database backup complete.");
    return 0;
}

// ---------------------------------------------------------------------------
// --backup-garage : catalog-driven object drain into a plain ustar tar
// ---------------------------------------------------------------------------

int backupGarage(const std::string& t_base_dir) {
    const DbContext ctx = connectDbContext(t_base_dir);
    const fs::path backup_dir = prepareBackupDir(t_base_dir);
    const std::string stamp = utcStamp("%Y%m%dT%H%M%SZ");

    // 1. The DB row for every object: (bucket, key, sha512, size = stored size)
    trantor::EventLoopThread loop_thread;
    loop_thread.run();
    const drogon::orm::DbClientPtr client = drogon::orm::DbClient::newPgClient(ctx.conn, 1, loop_thread.getLoop());
    struct Row {
        std::string bucket;
        std::string key;
        std::string sha512;
        std::int64_t size = 0;
    };
    std::vector<Row> rows;
    try {
        const drogon::orm::Result result =
            client->execSqlSync("SELECT bucket, key, sha512, size FROM storage.objects ORDER BY bucket, key");
        rows.reserve(result.size());
        for (const drogon::orm::Row& row : result) {
            Row r;
            r.bucket = row["bucket"].template as<std::string>();
            r.key = row["key"].template as<std::string>();
            r.sha512 = row["sha512"].template as<std::string>();
            r.size = row["size"].template as<std::int64_t>();
            // shar256 is bpchar: right-padded, trim trailing spaces defensively
            while (!r.sha512.empty() && r.sha512.back() == ' ') {
                r.sha512.pop_back();
            }
            rows.push_back(std::move(r));
        }
    } catch (const std::exception& e) {
        fmt::print(stderr, "error: cannot read storage.objects catalog: {}\n", e.what());
        return 1;
    }

    std::uintmax_t total_bytes = 0;
    for (const Row& r : rows) {
        if (r.size > 0) {
            total_bytes += static_cast<std::uintmax_t>(r.size);
        }
    }
    fmt::print("Backing up Garage objects (catalog {}:{}: {} object(s), ~{} bytes)\n", ctx.host, ctx.port, rows.size(), total_bytes);
    fmt::print("  hint: consistent point-in-time requires the datastore stopped\n");

    // 2. S3 session straight from .env values.
    S3Session s3;
    if (!s3.ready()) {
        fmt::print(stderr, "error: {}\n", s3.error());
        return 1;
    }

    // 3. stream into a plain tar; per-object sha512 must match the catalog.
    const std::string tmp_name = fmt::format(".sgrn-garage-{}.{}.tmp", stamp, ::getpid());
    const fs::path tmp = backup_dir / tmp_name;
    TarWriter tar(tmp);
    if (!tar.ok()) {
        fmt::print(stderr, "error: cannot create {}\n", tmp.string());
        return 1;
    }
    Sha512Stream tar_digest;

    size_t fetched = 0, skipped_missing = 0, skipped_mismatch = 0;
    std::uintmax_t carried_bytes = 0;
    std::vector<std::string> missing_sample, mismatch_sample;
    ProgressMeter meter(rows.size(), total_bytes);
    size_t current_idx = 0;
    for (const Row& row : rows) {
        ++current_idx;
        if (row.sha512.size() != 128) {
            ++skipped_mismatch;
            if (mismatch_sample.size() < 5) {
                mismatch_sample.push_back(fmt::format("{}/{} (bad sha512 column)", row.bucket, row.key));
            }
            meter.update(current_idx, carried_bytes);
            continue;
        }
        // Per object: fetch to a small scratch file (bounded disk extra =
        // the largest single object), verify sha512 + size against the
        // catalog row, then append into the tar. A missing object (not in
        // Garage) or a sha/size mismatch is skipped, counted and disclosed
        // in the manifest — one bad row never destroys the rest of the
        // archive, and the manifest is the restore-side reconciliation
        // contract either way.
        const std::string member = row.bucket + "/" + row.key;
        const fs::path scratch = backup_dir / fmt::format(".sgrn-obj-{}.bin", ::getpid());
        std::ofstream sink(scratch, std::ios::binary | std::ios::trunc);
        const S3FetchResult res = s3.get(row.bucket, row.key, sink);
        sink.close();
        if (!res.ok) {
            ++skipped_missing;
            if (missing_sample.size() < 5) {
                missing_sample.push_back(
                    fmt::format("{}/{} ({})", row.bucket, row.key, res.error.empty() ? "unknown S3 error" : res.error));
            }
            std::error_code ec;
            fs::remove(scratch, ec);
            meter.update(current_idx, carried_bytes);
            continue;
        }
        // fetched sha512/size already computed during the stream; the
        // catalog row (bpchar sha512, possibly padded) is the expectation.
        std::string expected = row.sha512;
        while (!expected.empty() && expected.back() == ' ') {
            expected.pop_back();
        }
        if (expected.size() > 128) {
            expected = expected.substr(expected.size() - 128);
        }
        if (res.sha512_hex != expected || res.bytes != static_cast<std::uintmax_t>(row.size)) {
            ++skipped_mismatch;
            if (mismatch_sample.size() < 5) {
                mismatch_sample.push_back(fmt::format("{}/{} (got {} bytes, sha {}... vs {}...)", row.bucket, row.key, res.bytes,
                    res.sha512_hex.substr(0, 12), expected.substr(0, 12)));
            }
            std::error_code ec;
            fs::remove(scratch, ec);
            meter.update(current_idx, carried_bytes);
            continue;
        }
        const std::uintmax_t fetched_size = res.bytes;
        if (!tar.addFile(member, scratch, fetched_size, tar_digest)) {
            fmt::print(stderr, "error: tar append failed for {} — aborting\n", member);
            fs::remove(scratch);
            return discardArtifact(tmp);
        }
        fs::remove(scratch);
        ++fetched;
        carried_bytes += fetched_size;
        meter.update(current_idx, carried_bytes);
    }
    meter.finish(fetched, carried_bytes);
    if (!tar.finalize(tar_digest)) {
        fmt::print(stderr, "error: tar finalize failed\n");
        return discardArtifact(tmp);
    }

    std::string arch = "n/a";
    if (const Result<std::string> digest = sgrn::utils::computeSha512File(tmp, sgrn::utils::HashEncoding::base64url); digest.hasValue()) {
        arch = digest.value();
    }
    const std::string artifact = fmt::format("sgrn-bck-{}.garage.tar", stamp);
    const fs::path final_path = backup_dir / artifact;
    if (!publishArtifact(tmp, final_path)) {
        return 1;
    }

    std::error_code size_ec;
    const std::uintmax_t bytes = fs::file_size(final_path, size_ec);
    std::string manifest = "{\n";
    auto field = [&manifest](const std::string& k, const std::string& v, bool last = false, bool quoted = true) {
        manifest += "  \"" + k + "\": ";
        if (quoted) {
            manifest += "\"";
            jsonEscapeInto(manifest, v);
            manifest += "\"";
        } else {
            manifest += v;
        }
        manifest += last ? "\n" : ",\n";
    };
    auto arrayField = [&manifest](const std::string& k, const std::vector<std::string>& t_items, bool last = false) {
        manifest += "  \"" + k + "\": [";
        for (size_t i = 0; i < t_items.size(); ++i) {
            manifest += i == 0 ? "\n" : ",\n";
            manifest += "    \"";
            jsonEscapeInto(manifest, t_items[i]);
            manifest += "\"";
        }
        manifest += t_items.empty() ? "]" : "\n  ]";
        manifest += last ? "\n" : ",\n";
    };
    field("kind", "garage");
    field("artifact", artifact);
    field("created_utc", utcStamp("%Y-%m-%dT%H:%M:%SZ"));
    field("source_host", machineName());
    field("catalog_host", ctx.host);
    field("catalog_port", ctx.port);
    field("catalog_db", ctx.db);
    field("tar", "plain ustar, NO compression (content is codec/object-level compressed)");
    field("objects_total", std::to_string(rows.size()), false, false);
    field("objects_carried", std::to_string(fetched), false, false);
    field("bytes", std::to_string(bytes), false, false);
    field("carried_object_bytes", std::to_string(carried_bytes), false, false);
    field("sha512", arch);
    field("missing_objects", std::to_string(skipped_missing), false, false);
    field("sha_mismatches", std::to_string(skipped_mismatch), true, false);
    if (!missing_sample.empty()) {
        arrayField("missing_sample", missing_sample);
    }
    if (!mismatch_sample.empty()) {
        arrayField("mismatch_sample", mismatch_sample, true);
    }
    manifest += "}\n";

    const fs::path manifest_path = backup_dir / (artifact + ".manifest.json");
    {
        std::ofstream out(manifest_path, std::ios::trunc);
        out << manifest;
    }
    ensureOwnerOnlyPerms(manifest_path);

    const bool is_consistent = (skipped_missing == 0 && skipped_mismatch == 0 && fetched == rows.size());

    fmt::print("\n━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\n");
    if (is_consistent) {
        fmt::print("  ✓ CONSISTENCY VERIFIED: 100% of cataloged objects accounted for\n");
        fmt::print("    • Database catalog    : {} objects ({})\n", rows.size(), formatBytes(total_bytes));
        fmt::print("    • Verified in Garage  : {} / {} (SHA-512 match)\n", fetched, rows.size());
        fmt::print("    • Missing objects     : 0\n");
        fmt::print("    • Corrupt / mismatch  : 0\n");
    } else {
        fmt::print("  ✗ CONSISTENCY WARNING: catalog drift or corrupt objects detected!\n");
        fmt::print("    • Database catalog    : {} objects ({})\n", rows.size(), formatBytes(total_bytes));
        fmt::print("    • Verified & archived : {} objects ({})\n", fetched, formatBytes(carried_bytes));
        if (skipped_missing > 0) {
            fmt::print("    • Missing in Garage   : {} (listed in manifest)\n", skipped_missing);
            for (const std::string& m : missing_sample) {
                fmt::print(stderr, "        - {}\n", m);
            }
        }
        if (skipped_mismatch > 0) {
            fmt::print("    • SHA-512 mismatches  : {} (listed in manifest)\n", skipped_mismatch);
            for (const std::string& m : mismatch_sample) {
                fmt::print(stderr, "        - {}\n", m);
            }
        }
    }
    fmt::print("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\n");
    fmt::print("  artifact: {}\n  sha512: {}\n  manifest: {}\n\n", final_path.string(), arch, manifest_path.string());
    SGRN_INFO("DatastoreBackup", "Garage backup complete.");
    return is_consistent ? 0 : 1;
}

// ---------------------------------------------------------------------------
// --verify-backup : cross-verify backup archive(s) against PostgreSQL catalog
// ---------------------------------------------------------------------------

int verifyBackup(const std::string& t_base_dir, const std::string& t_target) {
    const fs::path backup_dir = fs::path(t_base_dir) / "backup";
    if (!t_target.empty()) {
        const fs::path p(t_target);
        if (p.extension() == ".tar") {
            return verifyTarArchiveAgainstDb(t_base_dir, p);
        }
        if (p.extension() == ".pg") {
            const std::string verify_cmd = fmt::format("{}pg_restore --list {} > /dev/null 2>&1", deploymentBinPrefix(), p.string());
            if (std::system(verify_cmd.c_str()) == 0) {
                fmt::print("✓ PostgreSQL dump '{}' verified (valid TOC)\n", p.filename().string());
                return 0;
            } else {
                fmt::print(stderr, "✗ PostgreSQL dump '{}' failed TOC verification\n", p.filename().string());
                return 1;
            }
        }
        fmt::print(stderr, "error: unknown backup artifact type for '{}'\n", t_target);
        return 1;
    }

    const fs::path latest_pg = findLatestArchive(backup_dir, ".pg");
    const fs::path latest_tar = findLatestArchive(backup_dir, ".garage.tar");

    if (latest_pg.empty() && latest_tar.empty()) {
        fmt::print(stderr, "error: no backup artifacts found in {}\n", backup_dir.string());
        return 1;
    }

    int rc = 0;
    if (!latest_pg.empty()) {
        const std::string verify_cmd = fmt::format("{}pg_restore --list {} > /dev/null 2>&1", deploymentBinPrefix(), latest_pg.string());
        if (std::system(verify_cmd.c_str()) == 0) {
            fmt::print("PostgreSQL dump '{}' verified (valid TOC)\n", latest_pg.filename().string());
        } else {
            fmt::print(stderr, " PostgreSQL dump '{}' failed TOC verification\n", latest_pg.filename().string());
            rc = 1;
        }
    }
    if (!latest_tar.empty()) {
        if (verifyTarArchiveAgainstDb(t_base_dir, latest_tar) != 0) {
            rc = 1;
        }
    }
    return rc;
}

int backupKeyDb(const std::string& t_base_dir, const std::string& t_target) {
    fmt::print(stderr, "================================================================================\n"
                       "WARNING: KEY BACKUP SEPARATION NOTICE\n"
                       "The key store backup contains cryptographic keys (DEKs) used to encrypt data.\n"
                       "IT MUST BE STORED SEPARATELY FROM DATA AND POSTGRESQL BACKUPS.\n"
                       "Storing key backups on the same machine/medium as ciphertext backups nullifies\n"
                       "encryption-at-rest. If this key backup is lost, ALL encrypted files are lost.\n"
                       "================================================================================\n");

    const fs::path keys_db = fs::path(t_base_dir) / "keys" / "keys.db";
    if (!fs::exists(keys_db)) {
        fmt::print(stderr, "error: Key database not found at {}\n", keys_db.string());
        return 1;
    }

    fs::path target_file;
    if (!t_target.empty()) {
        target_file = fs::path(t_target);
    } else {
        const fs::path backup_dir = fs::path(t_base_dir) / "backup" / "keys";
        std::error_code ec;
        fs::create_directories(backup_dir, ec);
        ::chmod(backup_dir.c_str(), 0700);
        target_file = backup_dir / fmt::format("keys-{}.db", utcStamp());
    }

    const fs::path tmp_target = target_file.string() + ".tmp";

    sqlite3* src_db = nullptr;
    if (sqlite3_open_v2(keys_db.c_str(), &src_db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        fmt::print(stderr, "error: cannot open source key database: {}\n", sqlite3_errmsg(src_db));
        if (src_db)
            sqlite3_close_v2(src_db);
        return 1;
    }

    sqlite3* dst_db = nullptr;
    if (sqlite3_open_v2(tmp_target.c_str(), &dst_db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
        fmt::print(stderr, "error: cannot create destination backup file: {}\n", sqlite3_errmsg(dst_db));
        sqlite3_close_v2(src_db);
        if (dst_db)
            sqlite3_close_v2(dst_db);
        return 1;
    }

    sqlite3_backup* pBackup = sqlite3_backup_init(dst_db, "main", src_db, "main");
    if (!pBackup) {
        fmt::print(stderr, "error: sqlite3_backup_init failed: {}\n", sqlite3_errmsg(dst_db));
        sqlite3_close_v2(dst_db);
        sqlite3_close_v2(src_db);
        return 1;
    }

    int rc = sqlite3_backup_step(pBackup, -1);
    sqlite3_backup_finish(pBackup);
    sqlite3_close_v2(dst_db);
    sqlite3_close_v2(src_db);

    if (rc != SQLITE_DONE) {
        fmt::print(stderr, "error: backup failed with code {}\n", rc);
        std::error_code ec;
        fs::remove(tmp_target, ec);
        return 1;
    }

    ::chmod(tmp_target.c_str(), 0600);
    std::error_code ec;
    fs::rename(tmp_target, target_file, ec);
    if (ec) {
        fmt::print(stderr, "error: failed to rename backup file: {}\n", ec.message());
        return 1;
    }

    fmt::print("✓ Key database backed up to '{}' (mode 0600)\n", target_file.string());
    return 0;
}

int verifyKeys(const std::string& t_base_dir) {
    fmt::print("Reconciling encryption keys between SQLite and PostgreSQL...\n");
    const fs::path keys_db = fs::path(t_base_dir) / "keys" / "keys.db";

    const Result<void> perm_res = sgrn::datastore::crypto::verifyKeyDbPermissions(keys_db.string());
    if (perm_res.hasError()) {
        fmt::print(stderr, "✗ Key DB permissions check failed: {}\n", perm_res.error());
        return 1;
    }

    Result<std::unique_ptr<sgrn::datastore::crypto::SqliteKeyProvider>> provider_res =
        sgrn::datastore::crypto::SqliteKeyProvider::open(keys_db.string());
    if (provider_res.hasError()) {
        fmt::print(stderr, "✗ Cannot open key store: {}\n", provider_res.error());
        return 1;
    }
    const std::unique_ptr<sgrn::datastore::crypto::SqliteKeyProvider> provider = std::move(provider_res.value());

    const Result<std::vector<sgrn::utils::crypto::KeyRecord>> keys_res = provider->listForReconcile();
    if (keys_res.hasError()) {
        fmt::print(stderr, "✗ Failed to list keys from key store: {}\n", keys_res.error());
        return 1;
    }
    const std::vector<sgrn::utils::crypto::KeyRecord>& keys = keys_res.value();

    std::unordered_map<std::string, const sgrn::utils::crypto::KeyRecord*> key_map;
    int active_keys = 0;
    int pending_keys = 0;
    int shredded_keys = 0;
    for (const sgrn::utils::crypto::KeyRecord& k : keys) {
        key_map[k.key_id] = &k;
        if (k.status == sgrn::utils::crypto::KeyStatus::ACTIVE)
            ++active_keys;
        else if (k.status == sgrn::utils::crypto::KeyStatus::PENDING)
            ++pending_keys;
        else if (k.status == sgrn::utils::crypto::KeyStatus::SHREDDED)
            ++shredded_keys;
    }

    const DbContext ctx = connectDbContext(t_base_dir);
    trantor::EventLoopThread loop_thread;
    loop_thread.run();
    const drogon::orm::DbClientPtr client = drogon::orm::DbClient::newPgClient(ctx.conn, 1, loop_thread.getLoop());

    int discrepancies = 0;
    int verified_encrypted_files = 0;

    try {
        static constexpr char kBackupFileRowsQuery[] = "SELECT id, name, key_id, is_encrypted, created_at FROM storage.files "
                                                       "WHERE is_encrypted = true OR key_id IS NOT NULL";
        const drogon::orm::Result file_rows = client->execSqlSync(kBackupFileRowsQuery);

        std::unordered_set<std::string> referenced_key_ids;

        for (const drogon::orm::Row& row : file_rows) {
            const BackupFileRow file = sgrn::orm::fromRow<BackupFileRow, kBackupFileRowsQuery>(row);
            const int64_t fid = file.id;
            const std::string& fname = file.name;
            const bool is_enc = file.is_encrypted;
            const bool has_key_id = file.key_id.has_value();
            const std::string kid = file.key_id.value_or("");

            if (is_enc && !has_key_id) {
                fmt::print(stderr, "✗ File id={} ('{}') is_encrypted=true but key_id is NULL!\n", fid, fname);
                ++discrepancies;
                continue;
            }

            if (has_key_id) {
                referenced_key_ids.insert(kid);
                const std::unordered_map<std::string, const sgrn::utils::crypto::KeyRecord*>::const_iterator it = key_map.find(kid);
                if (it == key_map.end()) {
                    fmt::print(stderr, "✗ File id={} ('{}') references key_id '{}' which is missing from SQLite!\n", fid, fname, kid);
                    ++discrepancies;
                } else if (it->second->status == sgrn::utils::crypto::KeyStatus::SHREDDED) {
                    fmt::print("! Note: File id={} ('{}') references shredded key '{}' (unrecoverable)\n", fid, fname, kid);
                } else {
                    ++verified_encrypted_files;
                }
            }
        }

        // Check active keys in SQLite with no file row
        for (const sgrn::utils::crypto::KeyRecord& k : keys) {
            if (k.status == sgrn::utils::crypto::KeyStatus::ACTIVE) {
                if (!k.file_id.has_value() || referenced_key_ids.find(k.key_id) == referenced_key_ids.end()) {
                    fmt::print("! Warning: Active key '{}' has no corresponding row in storage.files\n", k.key_id);
                }
            }
        }

    } catch (const std::exception& e) {
        fmt::print(stderr, "error: database query failed: {}\n", e.what());
        return 1;
    }

    fmt::print("--------------------------------------------------\n");
    fmt::print(
        "Key store summary: {} total keys ({} active, {} pending, {} shredded)\n", keys.size(), active_keys, pending_keys, shredded_keys);
    fmt::print("PostgreSQL verified encrypted files: {}\n", verified_encrypted_files);
    if (discrepancies == 0) {
        fmt::print("✓ Key reconciliation PASSED (0 fatal discrepancies)\n");
        return 0;
    } else {
        fmt::print(stderr, "✗ Key reconciliation FAILED ({} fatal discrepancies)\n", discrepancies);
        return 1;
    }
}

} // namespace sgrn::datastore::bootstrap::backup
