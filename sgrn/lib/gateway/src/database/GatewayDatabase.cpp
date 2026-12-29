#include <fmt/color.h>
#include <fmt/core.h>
#include <sgrn/Result.hpp>
#include <sgrn/gateway/database/GatewayDatabase.hpp>
#include <sgrn/utils/json-dom.hpp>
#include <sgrn/utils/time.hpp>
#include <filesystem>
#include <sqlite_modern_cpp.h>
#include <stdexcept>
#include <string>
#include <string_view>

namespace sgrn::gateway::database
{
namespace
{

constexpr std::string_view kDatabaseFileName = "gateway.sqlite3";

}
GatewayDatabase::GatewayDatabase() = default;

GatewayDatabase::~GatewayDatabase() = default;

static sgrn::Result<void> createLogsTable(sqlite::database& t_db) {
    try {
        t_db << "CREATE TABLE IF NOT EXISTS logs ("
                "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                "timestamp INTEGER,"
                "level TEXT,"
                "message TEXT"
                ");";
        return {};
    } catch (const std::exception& e) {
        return fmt::format("Failed to create logs table: {}", e.what());
    }
}

static sgrn::Result<void> createEventsTable(sqlite::database& t_db) {
    try {
        t_db << "CREATE TABLE IF NOT EXISTS events ("
                "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                "timestamp INTEGER,"
                "event_type TEXT,"
                "origin_ip TEXT,"
                "details TEXT"
                ");";
        return {};
    } catch (const std::exception& e) {
        return fmt::format("Failed to create events table: {}", e.what());
    }
}

static sgrn::Result<void> createPendingBatchesTable(sqlite::database& t_db) {
    try {
        t_db << "CREATE TABLE IF NOT EXISTS pending_batches ("
                "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                "file_path TEXT UNIQUE,"
                "ts_start INTEGER,"
                "ts_end INTEGER,"
                "status TEXT"
                ");";
        return {};
    } catch (const std::exception& e) {
        return fmt::format("Failed to create pending_batches table: {}", e.what());
    }
}

static sgrn::Result<void> createClientsTable(sqlite::database& t_db) {
    try {
        t_db << "CREATE TABLE IF NOT EXISTS clients ("
                "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                "ip TEXT,"
                "connect_time INTEGER,"
                "disconnect_time INTEGER DEFAULT 0,"
                "bytes_sent INTEGER DEFAULT 0,"
                "bytes_received INTEGER DEFAULT 0"
                ");";
        return {};
    } catch (const std::exception& e) {
        return fmt::format("Failed to create clients table: {}", e.what());
    }
}

static sgrn::Result<void> createMetricsTable(sqlite::database& t_db) {
    try {
        t_db << "CREATE TABLE IF NOT EXISTS metrics ("
                "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                "timestamp INTEGER,"
                "name TEXT,"
                "value REAL"
                ");";
        return {};
    } catch (const std::exception& e) {
        return fmt::format("Failed to create metrics table: {}", e.what());
    }
}

static sgrn::Result<void> createConnectionsTable(sqlite::database& t_db) {
    try {
        t_db << "CREATE TABLE IF NOT EXISTS connections ("
                "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                "type TEXT,"
                "remote_ip TEXT,"
                "endpoint TEXT,"
                "first_seen INTEGER,"
                "last_seen INTEGER,"
                "event_count INTEGER DEFAULT 1,"
                "UNIQUE(type, remote_ip, endpoint)"
                ");";
        return {};
    } catch (const std::exception& e) {
        return fmt::format("Failed to create connections table: {}", e.what());
    }
}

static sgrn::Result<void> createAuthTables(sqlite::database& t_db) {
    try {
        t_db << "PRAGMA foreign_keys = ON;";
        t_db << "CREATE TABLE IF NOT EXISTS gateway_users ("
                "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                "username TEXT UNIQUE NOT NULL,"
                "password_hash TEXT NOT NULL,"
                "role TEXT NOT NULL DEFAULT 'viewer',"
                "source TEXT NOT NULL DEFAULT 'local',"
                "created_at INTEGER NOT NULL"
                ");";
        t_db << "CREATE TABLE IF NOT EXISTS gateway_sessions ("
                "token TEXT PRIMARY KEY,"
                "user_id INTEGER NOT NULL REFERENCES gateway_users(id) ON DELETE CASCADE,"
                "created_at INTEGER NOT NULL,"
                "expires_at INTEGER NOT NULL"
                ");";
        t_db << "CREATE TABLE IF NOT EXISTS gateway_path_rules ("
                "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                "path_prefix TEXT NOT NULL,"
                "visibility TEXT NOT NULL DEFAULT 'private',"
                "user_id INTEGER NOT NULL DEFAULT 0,"
                "access TEXT NOT NULL DEFAULT 'read',"
                "created_at INTEGER NOT NULL"
                ");";
        return {};
    } catch (const std::exception& e) {
        return fmt::format("Failed to create auth/path-rule tables: {}", e.what());
    }
}
sgrn::Result<std::filesystem::path, std::string> createDatabaseFile(const std::string& t_file_dir, const std::string_view t_file_name) {
    try {
        std::filesystem::create_directories(t_file_dir);
        return std::filesystem::path(t_file_dir) / t_file_name;

    } catch (const std::exception& e) {
        return fmt::format("Failed to create Database file: {}/{}, details: {}", t_file_dir, t_file_name, e.what());
    }
}
sgrn::Result<void, std::string> GatewayDatabase::initialize(const std::string& t_state_dir) {
    const auto db_path = createDatabaseFile(t_state_dir, kDatabaseFileName);
    IF_ERROR_PROPAGATE(db_path);
    std::lock_guard<std::mutex> lock(mu_);
    db_ = std::make_unique<sqlite::database>(db_path.value().string());

    if (auto res = createLogsTable(*db_); res.hasError())
        return res;
    if (auto res = createEventsTable(*db_); res.hasError())
        return res;
    if (auto res = createPendingBatchesTable(*db_); res.hasError())
        return res;
    if (auto res = createClientsTable(*db_); res.hasError())
        return res;
    if (auto res = createMetricsTable(*db_); res.hasError())
        return res;
    if (auto res = createConnectionsTable(*db_); res.hasError())
        return res;
    if (auto res = createAuthTables(*db_); res.hasError())
        return res;

    // LOW-3: Prune tables to a maximum of 10 000 rows on startup so the
    // SQLite file does not grow unboundedly on long-running edge devices.
    constexpr size_t kMaxRows = 10000;
    try {
        *db_ << "DELETE FROM logs WHERE id NOT IN (SELECT id FROM logs ORDER BY id DESC LIMIT ?);" << kMaxRows;
        *db_ << "DELETE FROM events WHERE id NOT IN (SELECT id FROM events ORDER BY id DESC LIMIT ?);" << kMaxRows;
        *db_ << "DELETE FROM metrics WHERE id NOT IN (SELECT id FROM metrics ORDER BY id DESC LIMIT ?);" << kMaxRows;
        *db_ << "VACUUM;";
    } catch (...) { /* non-fatal */
    }

    return {};
}

sgrn::Result<void> GatewayDatabase::logMessage(const std::string& t_level, const std::string& t_message) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        int64_t now = sgrn::utils::time::nowMilliseconds();
        *db_ << "INSERT INTO logs (timestamp, level, message) VALUES (?, ?, ?);" << now << t_level << t_message;
        return {};
    } catch (const std::exception& e) {
        return fmt::format("logMessage failed: {}", e.what());
    }
}

void GatewayDatabase::logInfo(const std::string& t_message) {
    (void)logMessage("INFO", t_message);
}

void GatewayDatabase::logWarning(const std::string& t_message) {
    (void)logMessage("WARNING", t_message);
}

void GatewayDatabase::logError(const std::string& t_message) {
    (void)logMessage("ERROR", t_message);
}

sgrn::Result<void> GatewayDatabase::logEvent(
    const std::string& t_event_type, const std::string& t_origin_ip, const std::string& t_details) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        int64_t now = sgrn::utils::time::nowMilliseconds();
        *db_ << "INSERT INTO events (timestamp, event_type, origin_ip, details) VALUES (?, ?, ?, ?);" << now << t_event_type << t_origin_ip
             << t_details;
        return {};
    } catch (const std::exception& e) {
        return fmt::format("logEvent failed: {}", e.what());
    }
}

sgrn::Result<void> GatewayDatabase::recordPendingBatch(const std::string& t_file_path, int64_t t_ts_start, int64_t t_ts_end) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        *db_ << "INSERT INTO pending_batches (file_path, ts_start, ts_end, status) VALUES (?, ?, ?, ?);" << t_file_path << t_ts_start
             << t_ts_end << "pending";
        return {};
    } catch (const std::exception& e) {
        return fmt::format("recordPendingBatch failed: {}", e.what());
    }
}

sgrn::Result<void> GatewayDatabase::markBatchSynced(int t_id) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        *db_ << "UPDATE pending_batches SET status = 'synced' WHERE id = ?;" << t_id;
        return {};
    } catch (const std::exception& e) {
        return fmt::format("markBatchSynced failed: {}", e.what());
    }
}

sgrn::Result<void> GatewayDatabase::deleteBatch(int t_id) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        *db_ << "DELETE FROM pending_batches WHERE id = ?;" << t_id;
        return {};
    } catch (const std::exception& e) {
        return fmt::format("deleteBatch failed: {}", e.what());
    }
}

sgrn::Result<void> GatewayDatabase::purgeSyncedBatches(int64_t t_older_than_ms) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        if (t_older_than_ms > 0) {
            *db_ << "DELETE FROM pending_batches WHERE status = 'synced' AND ts_end < ?;" << t_older_than_ms;
        } else {
            *db_ << "DELETE FROM pending_batches WHERE status = 'synced';";
        }
        return {};
    } catch (const std::exception& e) {
        return fmt::format("purgeSyncedBatches failed: {}", e.what());
    }
}

sgrn::Result<std::vector<BackendBatchRecord>> GatewayDatabase::getPendingBatches(int t_limit) {
    std::vector<BackendBatchRecord> batches;
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        *db_ << "SELECT id, file_path, ts_start, ts_end, status FROM pending_batches WHERE status = 'pending' ORDER BY id ASC LIMIT ?;"
             << t_limit >>
            [&batches](int t_id, std::string t_file_path, int64_t t_ts_start, int64_t t_ts_end, std::string status) {
                batches.push_back({t_id, t_file_path, t_ts_start, t_ts_end, status});
            };
        return batches;
    } catch (const std::exception& e) {
        return fmt::format("getPendingBatches failed: {}", e.what());
    }
}

sgrn::Result<int> GatewayDatabase::recordSouthConnection(const std::string& t_ip) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        int64_t now = sgrn::utils::time::nowMilliseconds();

        // 1. Log to legacy clients table
        *db_ << "INSERT INTO clients (ip, connect_time) VALUES (?, ?);" << t_ip << now;
        int cid = static_cast<int>(db_->last_insert_rowid());

        // 2. Log to unified connections table
        *db_ << "INSERT INTO connections (type, remote_ip, endpoint, first_seen, last_seen, event_count) "
                "VALUES ('South', ?, 'Snap7', ?, ?, 1) "
                "ON CONFLICT(type, remote_ip, endpoint) DO UPDATE SET "
                "last_seen = excluded.last_seen, "
                "event_count = event_count + 1;"
             << t_ip << now << now;

        return cid;
    } catch (const std::exception& e) {
        return fmt::format("recordSouthConnection failed: {}", e.what());
    }
}

sgrn::Result<void> GatewayDatabase::recordNorthConnection(const std::string& t_ip, const std::string& t_endpoint) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        int64_t now = sgrn::utils::time::nowMilliseconds();
        *db_ << "INSERT INTO connections (type, remote_ip, endpoint, first_seen, last_seen, event_count) "
                "VALUES ('North', ?, ?, ?, ?, 1) "
                "ON CONFLICT(type, remote_ip, endpoint) DO UPDATE SET "
                "last_seen = excluded.last_seen, "
                "event_count = event_count + 1;"
             << t_ip << t_endpoint << now << now;
        return {};
    } catch (const std::exception& e) {
        return fmt::format("recordNorthConnection failed: {}", e.what());
    }
}

sgrn::Result<void> GatewayDatabase::recordClientDisconnect(int t_session_id, uint64_t t_bytes_sent, uint64_t t_bytes_received) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        int64_t now = sgrn::utils::time::nowMilliseconds();
        *db_ << "UPDATE clients SET disconnect_time = ?, bytes_sent = ?, bytes_received = ? WHERE id = ?;" << now << t_bytes_sent
             << t_bytes_received << t_session_id;
        return {};
    } catch (const std::exception& e) {
        return fmt::format("recordClientDisconnect failed: {}", e.what());
    }
}

sgrn::Result<std::vector<ClientSession>> GatewayDatabase::getActiveSessions() {
    std::vector<ClientSession> sessions;
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        *db_ << "SELECT id, ip, connect_time, bytes_sent, bytes_received FROM clients WHERE disconnect_time = 0;" >>
            [&sessions](int t_id, std::string t_ip, int64_t connect, uint64_t sent, uint64_t recv) {
                sessions.push_back({t_id, t_ip, connect, 0, sent, recv});
            };
        return sessions;
    } catch (const std::exception& e) {
        return fmt::format("getActiveSessions failed: {}", e.what());
    }
}

sgrn::Result<std::vector<ConnectionRecord>> GatewayDatabase::getConnections() {
    std::vector<ConnectionRecord> records;
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        *db_ << "SELECT type, remote_ip, endpoint, first_seen, last_seen, event_count FROM connections ORDER BY last_seen DESC;" >>
            [&records](std::string type, std::string t_ip, std::string endp, int64_t first, int64_t last, int count) {
                records.push_back({type, t_ip, endp, first, last, count});
            };
        return records;
    } catch (const std::exception& e) {
        return fmt::format("getConnections failed: {}", e.what());
    }
}

sgrn::Result<void> GatewayDatabase::recordMetric(const std::string& t_name, double t_value) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        int64_t now = sgrn::utils::time::nowMilliseconds();
        *db_ << "INSERT INTO metrics (timestamp, name, value) VALUES (?, ?, ?);" << now << t_name << t_value;
        return {};
    } catch (const std::exception& e) {
        return fmt::format("recordMetric failed: {}", e.what());
    }
}

sgrn::Result<std::vector<GatewayDatabase::LogEntry>> GatewayDatabase::getLogs(int t_limit) {
    std::vector<LogEntry> logs;
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        *db_ << "SELECT timestamp, level, message FROM logs ORDER BY id DESC LIMIT ?;" << t_limit >>
            [&logs](int64_t ts, std::string t_level, std::string msg) { logs.push_back({ts, t_level, msg}); };
        return logs;
    } catch (const std::exception& e) {
        return fmt::format("getLogs failed: {}", e.what());
    }
}

sgrn::Result<std::string> GatewayDatabase::exportHistoricalDataToJson() {
    if (!db_)
        return "Database not initialized";

    try {
        // MED-8: Read each table in its own short lock window so logMessage /
        // logEvent callers are not starved during the full table scan.
        std::vector<std::tuple<int64_t, std::string, std::string>> logs;
        std::vector<std::tuple<int64_t, std::string, std::string, std::string>> events;
        std::vector<std::tuple<int64_t, std::string, double>> metrics;

        {
            std::lock_guard<std::mutex> lk(mu_);
            *db_ << "SELECT timestamp, level, message FROM logs;" >>
                [&](int64_t ts, std::string lvl, std::string msg) { logs.emplace_back(ts, std::move(lvl), std::move(msg)); };
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            *db_ << "SELECT timestamp, event_type, origin_ip, details FROM events;" >>
                [&](int64_t ts, std::string type, std::string t_ip, std::string det) {
                    events.emplace_back(ts, std::move(type), std::move(t_ip), std::move(det));
                };
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            *db_ << "SELECT timestamp, name, value FROM metrics;" >>
                [&](int64_t ts, std::string t_name, double val) { metrics.emplace_back(ts, std::move(t_name), val); };
        }

        sgrn::json::dom::StringBuffer sb;
        sgrn::json::dom::PrettyWriter<sgrn::json::dom::StringBuffer> writer(sb);
        writer.startObject();

        writer.key("logs");
        writer.startArray();
        for (auto& [ts, lvl, msg] : logs) {
            writer.startObject();
            writer.key("ts");
            writer.int64(ts);
            writer.key("level");
            writer.string(lvl.c_str(), static_cast<sgrn::json::dom::SizeType>(lvl.length()));
            writer.key("msg");
            writer.string(msg.c_str(), static_cast<sgrn::json::dom::SizeType>(msg.length()));
            writer.endObject();
        }
        writer.endArray();

        writer.key("events");
        writer.startArray();
        for (auto& [ts, type, t_ip, det] : events) {
            writer.startObject();
            writer.key("ts");
            writer.int64(ts);
            writer.key("type");
            writer.string(type.c_str(), static_cast<sgrn::json::dom::SizeType>(type.length()));
            writer.key("ip");
            writer.string(t_ip.c_str(), static_cast<sgrn::json::dom::SizeType>(t_ip.length()));
            writer.key("details");
            writer.string(det.c_str(), static_cast<sgrn::json::dom::SizeType>(det.length()));
            writer.endObject();
        }
        writer.endArray();

        writer.key("metrics");
        writer.startArray();
        for (auto& [ts, t_name, val] : metrics) {
            writer.startObject();
            writer.key("ts");
            writer.int64(ts);
            writer.key("name");
            writer.string(t_name.c_str(), static_cast<sgrn::json::dom::SizeType>(t_name.length()));
            writer.key("val");
            writer.float64(val);
            writer.endObject();
        }
        writer.endArray();

        writer.endObject();
        return sb.getString();
    } catch (const std::exception& e) {
        return fmt::format("exportHistoricalDataToJson failed: {}", e.what());
    }
}

sgrn::Result<void> GatewayDatabase::clearHistoricalData() {
    std::lock_guard<std::mutex> lock(mu_);
    if (!db_)
        return "Database not initialized";
    try {
        *db_ << "DELETE FROM logs;";
        *db_ << "DELETE FROM events;";
        *db_ << "DELETE FROM metrics;";
        *db_ << "VACUUM;";
        return {};
    } catch (const std::exception& e) {
        return fmt::format("clearHistoricalData failed: {}", e.what());
    }
}

sgrn::Result<int64_t> GatewayDatabase::countUsers() {
    std::lock_guard<std::mutex> lock(mu_);
    RETURN_ERROR_IF(!db_, "Database not initialized");
    try {
        int64_t count = 0;
        *db_ << "SELECT COUNT(*) FROM gateway_users;" >> count;
        return count;
    } catch (const std::exception& e) {
        RETURN_ERROR(fmt::format("countUsers failed: {}", e.what()));
    }
}

sgrn::Result<GatewayDatabase::GatewayUser> GatewayDatabase::createUser(
    const std::string& t_username, const std::string& t_password_hash, const std::string& t_role, const std::string& t_source) {
    std::lock_guard<std::mutex> lock(mu_);
    RETURN_ERROR_IF(!db_, "Database not initialized");
    try {
        const int64_t now = sgrn::utils::time::nowMilliseconds();
        *db_ << "INSERT INTO gateway_users (username, password_hash, role, source, created_at) VALUES (?, ?, ?, ?, ?);" << t_username
             << t_password_hash << t_role << t_source << now;
        const int64_t id = db_->last_insert_rowid();
        return GatewayUser{id, t_username, t_role, t_source, now};
    } catch (const std::exception& e) {
        RETURN_ERROR(fmt::format("createUser failed: {}", e.what()));
    }
}

sgrn::Result<std::optional<GatewayDatabase::GatewayUserAuth>> GatewayDatabase::findUserByUsername(const std::string& t_username) {
    std::lock_guard<std::mutex> lock(mu_);
    RETURN_ERROR_IF(!db_, "Database not initialized");
    try {
        std::optional<GatewayUserAuth> found;
        *db_ << "SELECT id, username, password_hash, role, source, created_at FROM gateway_users WHERE username = ?;" << t_username >>
            [&](int64_t id, std::string username, std::string pw_hash, std::string role, std::string source, int64_t created_at) {
                found = GatewayUserAuth{
                    GatewayUser{id, std::move(username), std::move(role), std::move(source), created_at}, std::move(pw_hash)};
            };
        return found;
    } catch (const std::exception& e) {
        RETURN_ERROR(fmt::format("findUserByUsername failed: {}", e.what()));
    }
}

sgrn::Result<std::vector<GatewayDatabase::GatewayUser>> GatewayDatabase::listUsers() {
    std::lock_guard<std::mutex> lock(mu_);
    RETURN_ERROR_IF(!db_, "Database not initialized");
    try {
        std::vector<GatewayUser> out;
        *db_ << "SELECT id, username, role, source, created_at FROM gateway_users ORDER BY id ASC;" >>
            [&](int64_t id, std::string username, std::string role, std::string source, int64_t created_at) {
                out.push_back(GatewayUser{id, std::move(username), std::move(role), std::move(source), created_at});
            };
        return out;
    } catch (const std::exception& e) {
        RETURN_ERROR(fmt::format("listUsers failed: {}", e.what()));
    }
}

sgrn::Result<void> GatewayDatabase::deleteUser(int64_t t_id) {
    std::lock_guard<std::mutex> lock(mu_);
    RETURN_ERROR_IF(!db_, "Database not initialized");
    try {
        *db_ << "DELETE FROM gateway_sessions WHERE user_id = ?;" << t_id;
        *db_ << "DELETE FROM gateway_path_rules WHERE user_id = ?;" << t_id;
        *db_ << "DELETE FROM gateway_users WHERE id = ?;" << t_id;
        return {};
    } catch (const std::exception& e) {
        RETURN_ERROR(fmt::format("deleteUser failed: {}", e.what()));
    }
}

sgrn::Result<void> GatewayDatabase::createSession(const std::string& t_token, int64_t t_user_id, int64_t t_expires_at_ms) {
    std::lock_guard<std::mutex> lock(mu_);
    RETURN_ERROR_IF(!db_, "Database not initialized");
    try {
        const int64_t now = sgrn::utils::time::nowMilliseconds();
        *db_ << "INSERT INTO gateway_sessions (token, user_id, created_at, expires_at) VALUES (?, ?, ?, ?);" << t_token << t_user_id << now
             << t_expires_at_ms;
        return {};
    } catch (const std::exception& e) {
        RETURN_ERROR(fmt::format("createSession failed: {}", e.what()));
    }
}

sgrn::Result<std::optional<GatewayDatabase::GatewayUser>> GatewayDatabase::findSessionUser(const std::string& t_token) {
    std::lock_guard<std::mutex> lock(mu_);
    RETURN_ERROR_IF(!db_, "Database not initialized");
    try {
        const int64_t now = sgrn::utils::time::nowMilliseconds();
        std::optional<GatewayUser> found;
        *db_ << "SELECT u.id, u.username, u.role, u.source, u.created_at "
                "FROM gateway_sessions s JOIN gateway_users u ON u.id = s.user_id "
                "WHERE s.token = ? AND s.expires_at > ?;"
             << t_token << now >>
            [&](int64_t id, std::string username, std::string role, std::string source, int64_t created_at) {
                found = GatewayUser{id, std::move(username), std::move(role), std::move(source), created_at};
            };
        return found;
    } catch (const std::exception& e) {
        RETURN_ERROR(fmt::format("findSessionUser failed: {}", e.what()));
    }
}

sgrn::Result<void> GatewayDatabase::deleteSession(const std::string& t_token) {
    std::lock_guard<std::mutex> lock(mu_);
    RETURN_ERROR_IF(!db_, "Database not initialized");
    try {
        *db_ << "DELETE FROM gateway_sessions WHERE token = ?;" << t_token;
        return {};
    } catch (const std::exception& e) {
        RETURN_ERROR(fmt::format("deleteSession failed: {}", e.what()));
    }
}

sgrn::Result<GatewayDatabase::PathRule> GatewayDatabase::createPathRule(
    const std::string& t_path_prefix, const std::string& t_visibility, int64_t t_user_id, const std::string& t_access) {
    std::lock_guard<std::mutex> lock(mu_);
    RETURN_ERROR_IF(!db_, "Database not initialized");
    try {
        const int64_t now = sgrn::utils::time::nowMilliseconds();
        *db_ << "INSERT INTO gateway_path_rules (path_prefix, visibility, user_id, access, created_at) VALUES (?, ?, ?, ?, ?);"
             << t_path_prefix << t_visibility << t_user_id << t_access << now;
        const int64_t id = db_->last_insert_rowid();
        return PathRule{id, t_path_prefix, t_visibility, t_user_id, t_access, now};
    } catch (const std::exception& e) {
        RETURN_ERROR(fmt::format("createPathRule failed: {}", e.what()));
    }
}

sgrn::Result<std::vector<GatewayDatabase::PathRule>> GatewayDatabase::listPathRules() {
    std::lock_guard<std::mutex> lock(mu_);
    RETURN_ERROR_IF(!db_, "Database not initialized");
    try {
        std::vector<PathRule> out;
        *db_ << "SELECT id, path_prefix, visibility, user_id, access, created_at FROM gateway_path_rules ORDER BY path_prefix ASC, id "
                "ASC;" >>
            [&](int64_t id, std::string prefix, std::string visibility, int64_t user_id, std::string access, int64_t created_at) {
                out.push_back(PathRule{id, std::move(prefix), std::move(visibility), user_id, std::move(access), created_at});
            };
        return out;
    } catch (const std::exception& e) {
        RETURN_ERROR(fmt::format("listPathRules failed: {}", e.what()));
    }
}

sgrn::Result<void> GatewayDatabase::deletePathRule(int64_t t_id) {
    std::lock_guard<std::mutex> lock(mu_);
    RETURN_ERROR_IF(!db_, "Database not initialized");
    try {
        *db_ << "DELETE FROM gateway_path_rules WHERE id = ?;" << t_id;
        return {};
    } catch (const std::exception& e) {
        RETURN_ERROR(fmt::format("deletePathRule failed: {}", e.what()));
    }
}

} // namespace sgrn::gateway::database
