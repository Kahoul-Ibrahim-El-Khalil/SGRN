// Semantic search ACL regression test.
//
// The fixture intentionally uses deterministic unit vectors. It does not run
// an embedding model and skips cleanly when PostgreSQL lacks pgvector.
#include "pg-fixture.hpp"

#include <sgrn/datastore/services/search.hpp>

#include <drogon/HttpAppFramework.h>
#include <drogon/orm/DbClient.h>
#include <libpq-fe.h>

#include <chrono>
#include <cstdio>
#include <memory>
#include <regex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace
{

using sgrn::datastore::filters::AdminLevel;
using sgrn::datastore::filters::DomainPermissionGrant;
using sgrn::datastore::filters::HydratedAccessContext;
using sgrn::datastore::services::search::SearchActor;
using sgrn::datastore::services::search::SearchQuery;
using sgrn::datastore::services::search::SearchService;

int failures = 0;
#define CHECK(x)                                                                                                                           \
    do {                                                                                                                                   \
        if (!(x)) {                                                                                                                        \
            ++failures;                                                                                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);                                                                       \
        }                                                                                                                                  \
    } while (0)

struct ConnParts {
    std::string host;
    std::string port;
    std::string db;
    std::string user;
};

ConnParts parseConn(const std::string& conn) {
    ConnParts out;
    std::regex item(R"((host|port|dbname|user)=([^ ]+))");
    for (std::sregex_iterator it(conn.begin(), conn.end(), item), end; it != end; ++it) {
        const std::string key = (*it)[1];
        const std::string value = (*it)[2];
        if (key == "host")
            out.host = value;
        else if (key == "port")
            out.port = value;
        else if (key == "dbname")
            out.db = value;
        else if (key == "user")
            out.user = value;
    }
    return out;
}

bool exec(PGconn* db, const std::string& sql) {
    PGresult* result = PQexec(db, sql.c_str());
    if (!result || (PQresultStatus(result) != PGRES_COMMAND_OK && PQresultStatus(result) != PGRES_TUPLES_OK)) {
        std::printf("SQL setup failed: %s\n", db ? PQerrorMessage(db) : "no connection");
        if (result)
            PQclear(result);
        return false;
    }
    PQclear(result);
    return true;
}

std::string vec(double first) {
    std::string out = "[" + std::to_string(first);
    for (int i = 1; i < 1024; ++i)
        out += ",0";
    return out + "]";
}

SearchActor reader(int id, const std::string& org, const std::string& domain, bool allow) {
    SearchActor a;
    a.user_id = id;
    a.organisation = org;
    a.domain = domain;
    a.admin_level = AdminLevel::NONE;
    a.can_read_personal = false;
    if (allow) {
        a.domain_permissions.push_back(DomainPermissionGrant{domain, "/", true, false, false, false, true});
    }
    return a;
}

} // namespace

int main() {
    sgrn::test::PgFixture fixture("sgrn_semantic_acl");
    if (!fixture.available()) {
        std::printf("semantic_search_acl_test: SKIP: %s\n", fixture.skipReason().c_str());
        return 0;
    }

    PGconn* pg = PQconnectdb(fixture.adminConnInfo().c_str());
    if (!pg || PQstatus(pg) != CONNECTION_OK) {
        std::printf("semantic_search_acl_test: SKIP: fixture connection unavailable\n");
        if (pg)
            PQfinish(pg);
        return 0;
    }
    PGresult* ext = PQexec(pg, "SELECT 1 FROM pg_extension WHERE extname='vector'");
    const bool has_vector = ext && PQresultStatus(ext) == PGRES_TUPLES_OK && PQntuples(ext) > 0;
    if (ext)
        PQclear(ext);
    if (!has_vector) {
        std::printf("semantic_search_acl_test: SKIP: PostgreSQL vector extension is unavailable\n");
        PQfinish(pg);
        return 0;
    }

    CHECK(exec(pg, "INSERT INTO core.organisations(name) VALUES ('ACL-Org-A'), ('ACL-Org-B') ON CONFLICT DO NOTHING"));
    CHECK(
        exec(pg, "INSERT INTO core.domains(organisation,name) VALUES ('ACL-Org-A','plant'), ('ACL-Org-B','plant') ON CONFLICT DO NOTHING"));
    CHECK(exec(pg,
        "INSERT INTO core.users(organisation,first_name,family_name,email,password,domain,status,is_active) "
        "VALUES ('ACL-Org-A','A','Reader','acl-a@example.test',crypt('x',gen_salt('bf')),'plant','active',true), "
        "('ACL-Org-B','B','Reader','acl-b@example.test',crypt('x',gen_salt('bf')),'plant','active',true) ON CONFLICT(email) DO NOTHING"));
    CHECK(exec(pg, "INSERT INTO core.sessions(user_id,token,ip) SELECT id, gen_random_uuid(),'127.0.0.1'::inet FROM core.users WHERE email "
                   "IN ('acl-a@example.test','acl-b@example.test') ON CONFLICT DO NOTHING"));
    CHECK(exec(pg, "INSERT INTO storage.files(name,user_id,session_id,domain,domain_id,full_path,extension) "
                   "SELECT 'allowed.md',u.id,s.id,'plant',d.id,'/allowed.md','md' FROM core.users u JOIN core.sessions s ON s.user_id=u.id "
                   "JOIN core.domains d ON d.organisation='ACL-Org-A' AND d.name='plant' WHERE u.email='acl-a@example.test' LIMIT 1"));
    CHECK(exec(pg, "INSERT INTO storage.files(name,user_id,session_id,domain,domain_id,full_path,extension) "
                   "SELECT 'hidden.md',u.id,s.id,'plant',d.id,'/hidden.md','md' FROM core.users u JOIN core.sessions s ON s.user_id=u.id "
                   "JOIN core.domains d ON d.organisation='ACL-Org-A' AND d.name='plant' WHERE u.email='acl-a@example.test' LIMIT 1"));
    CHECK(exec(pg, "INSERT INTO storage.files(name,user_id,session_id,domain,domain_id,full_path,extension) "
                   "SELECT 'other.md',u.id,s.id,'plant',d.id,'/other.md','md' FROM core.users u JOIN core.sessions s ON s.user_id=u.id "
                   "JOIN core.domains d ON d.organisation='ACL-Org-B' AND d.name='plant' WHERE u.email='acl-b@example.test' LIMIT 1"));
    CHECK(exec(pg, "INSERT INTO "
                   "indexing.documents(organisation,domain,file_id,full_path,domain_id,owner_user_id,extraction_status,semantic_status,"
                   "semantic_chunk_count,permission_state) "
                   "SELECT u.organisation, f.domain, f.id, f.full_path, f.domain_id, f.user_id, 'extracted','indexed',1,'allowed' "
                   "FROM storage.files f JOIN core.users u ON u.id=f.user_id WHERE f.name IN ('allowed.md','hidden.md','other.md')"));
    CHECK(exec(pg, "INSERT INTO storage.objects(bucket,key,sha512,size,original_size) VALUES "
                   "('sgrn-uploads','acl-object','acl-hash',10,10) ON CONFLICT DO NOTHING"));
    CHECK(exec(pg, "INSERT INTO "
                   "indexing.semantic_chunks(document_id,file_id,chunk_index,object_id,object_bucket,object_key,content_hash,embedding_"
                   "model,embedding) "
                   "SELECT d.id,d.file_id,0,o.id,'sgrn-uploads','acl-object','acl-hash','test',CASE WHEN f.name='allowed.md' THEN '" +
                       vec(1.0) + "'::vector WHEN f.name='hidden.md' THEN '" + vec(0.99) + "'::vector ELSE '" + vec(0.98) +
                       "'::vector END FROM indexing.documents d JOIN storage.files f ON f.id=d.file_id CROSS JOIN storage.objects o WHERE "
                       "o.key='acl-object' ON CONFLICT DO NOTHING"));

    const ConnParts c = parseConn(fixture.adminConnInfo());
    drogon::orm::PostgresConfig cfg;
    cfg.host = c.host;
    cfg.port = static_cast<unsigned short>(std::stoi(c.port));
    cfg.databaseName = c.db;
    cfg.username = c.user;
    cfg.password = std::getenv("PGPASSWORD") ? std::getenv("PGPASSWORD") : "";
    cfg.connectionNumber = 1;
    cfg.name = "default";
    cfg.isFast = false;
    cfg.timeout = 5.0;
    cfg.autoBatch = false;
    drogon::app().addDbClient(cfg);
    std::thread loop([] { drogon::app().run(); });
    loop.detach();
    drogon::orm::DbClientPtr client;
    for (int i = 0; i < 300 && !client; ++i) {
        if (drogon::app().isRunning()) {
            client = drogon::app().getDbClient();
            if (client && !client->hasAvailableConnections())
                client.reset();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (!client) {
        std::printf("semantic_search_acl_test: SKIP: Drogon database client unavailable\n");
        PQfinish(pg);
        return 0;
    }

    SearchService service;
    SearchQuery q;
    q.query = "flare";
    q.mode = "semantic";
    q.embedding = vec(1.0);
    q.limit = 5;
    auto result = drogon::sync_wait(service.searchDocuments(reader(101, "ACL-Org-A", "plant", true), q));
    CHECK(!result.hasError());
    if (!result.hasError()) {
        CHECK(result->hits.size() == 1);
        if (!result->hits.empty())
            CHECK(result->hits.front().full_path == "/allowed.md");
    }
    auto denied = drogon::sync_wait(service.searchDocuments(reader(102, "ACL-Org-B", "plant", false), q));
    CHECK(!denied.hasError() && denied->hits.empty());
    auto admin = reader(103, "ACL-Org-A", "plant", false);
    admin.admin_level = AdminLevel::DOMAIN;
    admin.admin_domain_ids.push_back(1);
    auto admin_result = drogon::sync_wait(service.searchDocuments(admin, q));
    CHECK(!admin_result.hasError());
    auto system = reader(104, "ACL-Org-A", "plant", false);
    system.is_platform_admin = true;
    auto system_result = drogon::sync_wait(service.searchDocuments(system, q));
    CHECK(!system_result.hasError() && system_result->hits.size() >= 2);

    std::printf("semantic_search_acl_test: %s\n", failures == 0 ? "PASS" : "FAIL");
    PQfinish(pg);
    std::fflush(stdout);
    _exit(failures == 0 ? 0 : 1);
}
