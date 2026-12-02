// cmd-indexing.cpp — document indexing & full-text/trigram search commands.
#include "../shell-common.hpp"

#include <sgrn/utils/glaze.hpp>

namespace sgrn::datastore::shell
{

namespace
{

struct ScopeBody {
    std::optional<std::string> organisation;
    std::optional<std::string> domain;
    std::optional<int64_t> directory_id;
    std::optional<std::string> path_prefix;
    std::optional<int64_t> file_id;
};

struct IndexFileBody {
    int64_t file_id{0};
    bool force{false};
};

struct IndexPendingBody {
    std::optional<std::string> organisation;
    std::optional<std::string> domain;
    std::optional<int64_t> directory_id;
    std::optional<std::string> path_prefix;
    std::optional<int64_t> file_id;
    int32_t limit{25};
};

struct BootstrapResult {
    int64_t inserted_count{0};
};

struct IndexedDocumentSummary {
    int64_t id{0};
    int64_t file_id{0};
    std::string organisation;
    std::string domain;
    std::string full_path;
    std::string extraction_status;
    std::optional<std::string> extractor_version;
    std::optional<std::string> extracted_at;
    std::optional<std::string> extraction_error;
    int64_t text_length{0};
};

struct BatchIndexResult {
    int64_t processed{0};
    int64_t succeeded{0};
    int64_t failed{0};
    std::vector<IndexedDocumentSummary> documents;
};

struct IndexingStatusCounts {
    int64_t total{0};
    int64_t pending{0};
    int64_t extracted{0};
    int64_t failed{0};
    int64_t superseded{0};
};

struct IndexingStatusResponse {
    IndexingStatusCounts counts;
    std::optional<IndexedDocumentSummary> document;
};

struct QueueJob {
    int64_t id{0};
    int64_t file_id{0};
    std::string full_path;
    std::string domain;
    std::string status;
    int32_t attempts{0};
    std::string last_error;
    std::string created_at;
    std::string available_at;
    std::string locked_at;
    std::string completed_at;
};

struct QueueResponse {
    std::vector<QueueJob> jobs;
    int64_t next_cursor{0};
};

struct RemoveDocumentResponse {
    bool removed{false};
    int64_t file_id{0};
};

struct SearchHit {
    int64_t document_id{0};
    int64_t file_id{0};
    std::string organisation;
    std::string domain;
    std::string full_path;
    std::optional<std::string> mime_type;
    std::optional<std::string> extension;
    int64_t original_size{0};
    double rank{0.0};
    std::string snippet;
    std::optional<std::string> extracted_at;
    int64_t total_hits{0};
};

struct SearchResponse {
    std::string query;
    std::string mode;
    int64_t total_hits{0};
    std::vector<SearchHit> hits;
};

std::string urlEncode(const std::string& t_val) {
    std::string out;
    out.reserve(t_val.size());
    for (unsigned char c : t_val) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out += fmt::format("%{:02X}", c);
        }
    }
    return out;
}

std::optional<int64_t> parsePositiveInt(const std::string& t_raw) {
    if (t_raw.empty())
        return std::nullopt;
    try {
        size_t idx = 0;
        int64_t val = std::stoll(t_raw, &idx);
        if (idx == t_raw.size() && val > 0)
            return val;
    } catch (...) {
    }
    return std::nullopt;
}

} // namespace

Result<void> DatastoreShell::cmdIndexStatus(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(!client_, "not connected");

    std::string query;
    auto appendParam = [&](const std::string& k, const std::string& v) {
        if (v.empty())
            return;
        query += (query.empty() ? "?" : "&");
        query += k + "=" + urlEncode(v);
    };

    appendParam("organisation", shellFlag(t_args, "--org"));
    appendParam("domain", shellFlag(t_args, "--domain"));
    appendParam("path", shellFlag(t_args, "--path"));
    appendParam("file_id", shellFlag(t_args, "--file-id"));

    Result<IndexingStatusResponse, std::string> res =
        client_->makeTypedRequest<IndexingStatusResponse>("GET", "/api/v1/indexing/status" + query);
    RETURN_IF(res.hasError(), res.error());

    const IndexingStatusCounts& c = res.value().counts;
    fmt::print("total={}  pending={}  extracted={}  failed={}  superseded={}\n", c.total, c.pending, c.extracted, c.failed, c.superseded);
    if (res.value().document) {
        const IndexedDocumentSummary& d = *res.value().document;
        fmt::print("document #{}: file_id={} domain={} path={} status={} text_length={}\n", d.id, d.file_id, d.domain, d.full_path,
            d.extraction_status, d.text_length);
        if (d.extraction_error && !d.extraction_error->empty())
            fmt::print("error: {}\n", *d.extraction_error);
    }
    return {};
}

Result<void> DatastoreShell::cmdIndexQueue(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(!client_, "not connected");

    std::string query;
    auto appendParam = [&](const std::string& k, const std::string& v) {
        if (v.empty())
            return;
        query += (query.empty() ? "?" : "&");
        query += k + "=" + urlEncode(v);
    };

    appendParam("status", shellFlag(t_args, "--status"));
    appendParam("domain", shellFlag(t_args, "--domain"));
    appendParam("limit", shellFlag(t_args, "--limit"));
    appendParam("cursor", shellFlag(t_args, "--cursor"));

    Result<QueueResponse, std::string> res = client_->makeTypedRequest<QueueResponse>("GET", "/api/v1/indexing/queue" + query);
    RETURN_IF(res.hasError(), res.error());

    if (res.value().jobs.empty()) {
        fmt::print("(indexing queue is empty)\n");
        return {};
    }

    std::vector<std::vector<std::string>> rows;
    rows.reserve(res.value().jobs.size());
    for (const QueueJob& j : res.value().jobs) {
        rows.push_back({
            std::to_string(j.id),
            std::to_string(j.file_id),
            j.status,
            std::to_string(j.attempts),
            j.domain,
            j.full_path,
            j.last_error,
        });
    }
    printTable({"JOB", "FILE", "STATUS", "ATTEMPTS", "DOMAIN", "PATH", "ERROR"}, std::move(rows), {0, 1, 3});
    if (res.value().next_cursor > 0)
        fmt::print("next_cursor: {}\n", res.value().next_cursor);
    return {};
}

Result<void> DatastoreShell::cmdIndexBootstrap(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(!client_, "not connected");

    ScopeBody body;
    if (std::string org = shellFlag(t_args, "--org"); !org.empty())
        body.organisation = org;
    if (std::string dom = shellFlag(t_args, "--domain"); !dom.empty())
        body.domain = dom;
    if (std::string p = shellFlag(t_args, "--path"); !p.empty())
        body.path_prefix = p;
    if (std::optional<int64_t> fid = parsePositiveInt(shellFlag(t_args, "--file-id")))
        body.file_id = *fid;

    Result<std::string, sgrn::json::JsonError> payload = sgrn::json::writeOmitNull(body);
    RETURN_IF(payload.hasError(), Error("Failed to serialize request"));

    Result<BootstrapResult, std::string> res =
        client_->makeTypedRequest<BootstrapResult>("POST", "/api/v1/indexing/bootstrap", payload.value());
    RETURN_IF(res.hasError(), res.error());

    fmt::print("bootstrapped {} document(s)\n", res.value().inserted_count);
    return {};
}

Result<void> DatastoreShell::cmdIndexFile(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(!client_, "not connected");

    std::vector<std::string> pos = shellPositionals(t_args);
    RETURN_ERROR_IF(pos.empty(), "usage: index-file <FILE-ID-or-PATH> [--force]");

    int64_t file_id = 0;
    if (std::optional<int64_t> parsed = parsePositiveInt(pos[0])) {
        file_id = *parsed;
    } else {
        const std::string abs = normalizePath(pos[0]);
        Result<std::optional<Resolved>> hit = resolve(abs);
        RETURN_IF(hit.hasError(), hit.error());
        RETURN_ERROR_IF(!hit.value() || hit.value()->is_dir || !hit.value()->id, "no such file: " + abs);
        file_id = *hit.value()->id;
    }

    IndexFileBody body{.file_id = file_id, .force = shellHasFlag(t_args, "--force")};
    Result<std::string, sgrn::json::JsonError> payload = sgrn::json::write(body);
    RETURN_IF(payload.hasError(), Error("Failed to serialize request"));

    Result<IndexedDocumentSummary, std::string> res =
        client_->makeTypedRequest<IndexedDocumentSummary>("POST", "/api/v1/indexing/index", payload.value());
    RETURN_IF(res.hasError(), res.error());

    const IndexedDocumentSummary& d = res.value();
    fmt::print("indexed doc #{} (file_id={}): status={} text_length={}\n", d.id, d.file_id, d.extraction_status, d.text_length);
    if (d.extraction_error && !d.extraction_error->empty())
        fmt::print("error: {}\n", *d.extraction_error);
    return {};
}

Result<void> DatastoreShell::cmdIndexPending(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(!client_, "not connected");

    IndexPendingBody body;
    if (std::string org = shellFlag(t_args, "--org"); !org.empty())
        body.organisation = org;
    if (std::string dom = shellFlag(t_args, "--domain"); !dom.empty())
        body.domain = dom;
    if (std::string p = shellFlag(t_args, "--path"); !p.empty())
        body.path_prefix = p;
    if (std::optional<int64_t> lim = parsePositiveInt(shellFlag(t_args, "--limit")))
        body.limit = static_cast<int32_t>(*lim);

    Result<std::string, sgrn::json::JsonError> payload = sgrn::json::writeOmitNull(body);
    RETURN_IF(payload.hasError(), Error("Failed to serialize request"));

    Result<BatchIndexResult, std::string> res =
        client_->makeTypedRequest<BatchIndexResult>("POST", "/api/v1/indexing/pending", payload.value());
    RETURN_IF(res.hasError(), res.error());

    const BatchIndexResult& b = res.value();
    fmt::print("processed={} succeeded={} failed={}\n", b.processed, b.succeeded, b.failed);
    if (!b.documents.empty()) {
        std::vector<std::vector<std::string>> rows;
        rows.reserve(b.documents.size());
        for (const IndexedDocumentSummary& d : b.documents) {
            rows.push_back({
                std::to_string(d.file_id),
                d.extraction_status,
                std::to_string(d.text_length),
                d.domain,
                d.full_path,
                d.extraction_error.value_or(""),
            });
        }
        printTable({"FILE", "STATUS", "CHARS", "DOMAIN", "PATH", "ERROR"}, std::move(rows), {0, 2});
    }
    return {};
}

Result<void> DatastoreShell::cmdIndexRm(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(!client_, "not connected");
    RETURN_ERROR_IF(t_args.empty(), "usage: index-rm <FILE-ID-or-PATH>");

    int64_t file_id = 0;
    if (std::optional<int64_t> parsed = parsePositiveInt(t_args[0])) {
        file_id = *parsed;
    } else {
        const std::string abs = normalizePath(t_args[0]);
        Result<std::optional<Resolved>> hit = resolve(abs);
        RETURN_IF(hit.hasError(), hit.error());
        RETURN_ERROR_IF(!hit.value() || hit.value()->is_dir || !hit.value()->id, "no such file: " + abs);
        file_id = *hit.value()->id;
    }

    Result<RemoveDocumentResponse, std::string> res =
        client_->makeTypedRequest<RemoveDocumentResponse>("DELETE", "/api/v1/indexing/document?file_id=" + std::to_string(file_id));
    RETURN_IF(res.hasError(), res.error());

    fmt::print("removed={} file_id={}\n", res.value().removed ? "true" : "false", res.value().file_id);
    return {};
}

Result<void> DatastoreShell::cmdSearch(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(!client_, "not connected");

    std::vector<std::string> pos = shellPositionals(t_args, {"--domain", "--limit", "--offset", "--mode", "--org", "--path", "--ext"});
    RETURN_ERROR_IF(pos.empty(), "usage: search <QUERY> [--domain D] [--mode fts|trigram] [--limit N] [--offset N]");

    std::string q;
    for (size_t i = 0; i < pos.size(); ++i) {
        if (i > 0)
            q += ' ';
        q += pos[i];
    }

    std::string query = "?q=" + urlEncode(q);
    auto appendParam = [&](const std::string& k, const std::string& v) {
        if (!v.empty())
            query += "&" + k + "=" + urlEncode(v);
    };
    appendParam("domain", shellFlag(t_args, "--domain"));
    appendParam("mode", shellFlag(t_args, "--mode"));
    appendParam("limit", shellFlag(t_args, "--limit"));
    appendParam("offset", shellFlag(t_args, "--offset"));
    appendParam("organisation", shellFlag(t_args, "--org"));
    appendParam("path", shellFlag(t_args, "--path"));
    appendParam("extension", shellFlag(t_args, "--ext"));

    Result<SearchResponse, std::string> res = client_->makeTypedRequest<SearchResponse>("GET", "/api/v1/search" + query);
    RETURN_IF(res.hasError(), res.error());

    const SearchResponse& sr = res.value();
    fmt::print("mode={} total_hits={}\n", sr.mode, sr.total_hits);
    if (sr.hits.empty()) {
        return {};
    }

    std::vector<std::vector<std::string>> rows;
    rows.reserve(sr.hits.size());
    for (const SearchHit& h : sr.hits) {
        std::string snip = h.snippet;
        std::replace(snip.begin(), snip.end(), '\n', ' ');
        if (snip.size() > 80) {
            snip.resize(77);
            snip += "...";
        }
        rows.push_back({
            std::to_string(h.file_id),
            fmt::format("{:.3f}", h.rank),
            h.domain,
            h.full_path,
            snip,
        });
    }
    printTable({"FILE", "RANK", "DOMAIN", "PATH", "SNIPPET"}, std::move(rows), {0, 1});
    return {};
}

} // namespace sgrn::datastore::shell
