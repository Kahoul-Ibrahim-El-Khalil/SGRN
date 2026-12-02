#include <sgrn/datastore/services/WebhookService.hpp>

#include <drogon/HttpClient.h>
#include <drogon/orm/CoroMapper.h>
#include <sgrn/datastore/core/orm-glaze.hpp>
#include <sgrn/datastore/utils/safe-access.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/utils/hashing.hpp>
#include <sgrn/utils/jsoncpp.hpp>

namespace sgrn::datastore::services
{
using drogon::Task;

using sgrn::datastore::core::getDbClient;

namespace
{
struct WebhookEnvelope {
    std::string event;
    std::string timestamp;
    sgrn::json::RawJson data;
};

struct WebhookDispatchRow {
    std::string url;
    std::optional<std::string> secret;
};

struct WebhookCreatedRow {
    int32_t id{0};
    std::string created_at;
};

static constexpr char kDispatchWebhooksQuery[] = "SELECT url, secret FROM core.webhooks "
                                                 "WHERE organisation = $1 AND is_active = true "
                                                 "AND (events IS NULL OR $2 = ANY(events))";
static constexpr char kCreateWebhookQuery[] =
    "INSERT INTO core.webhooks (organisation, url, secret) VALUES ($1, $2, $3) RETURNING id, created_at";
} // namespace

WebhookService& WebhookService::instance() {
    static WebhookService inst;
    return inst;
}

std::string WebhookService::calculateHmacSha256(const std::string& secret, const std::string& payload) {
    Result<std::string> res = sgrn::utils::computeHmacSha256(secret, payload, sgrn::utils::HashEncoding::hex);
    return res.hasValue() ? *res : std::string{};
}

void WebhookService::recordDeadLetter(WebhookDeadLetter entry) {
    static constexpr size_t kMaxDeadLetters = 256;
    std::lock_guard<std::mutex> lock(dead_letters_mu_);
    if (dead_letters_.size() >= kMaxDeadLetters) {
        dead_letters_.pop_front();
    }
    dead_letters_.push_back(std::move(entry));
}

std::vector<WebhookDeadLetter> WebhookService::getDeadLetters() const {
    std::lock_guard<std::mutex> lock(dead_letters_mu_);
    return {dead_letters_.begin(), dead_letters_.end()};
}

void WebhookService::clearDeadLetters() {
    std::lock_guard<std::mutex> lock(dead_letters_mu_);
    dead_letters_.clear();
}

void WebhookService::sendHttpRequest(
    const std::string& url, const std::string& secret, const std::string& event_type, const std::string& body) {
    const std::string sig = secret.empty() ? std::string{} : calculateHmacSha256(secret, body);

    drogon::async_run([this, url, sig, event_type, body]() -> Task<void> {
        static constexpr int kMaxAttempts = 3;
        static constexpr double kBackoffSeconds[kMaxAttempts] = {1.0, 4.0, 16.0};

        int32_t last_status = 0;
        std::string last_error;

        for (int attempt = 1; attempt <= kMaxAttempts; ++attempt) {
            try {
                auto client = drogon::HttpClient::newHttpClient(url);
                auto req = drogon::HttpRequest::newHttpRequest();
                req->setMethod(drogon::Post);
                req->setBody(body);
                req->setContentTypeCode(drogon::CT_APPLICATION_JSON);
                req->addHeader("X-SGRN-Event", event_type);
                req->addHeader("X-SGRN-Attempt", std::to_string(attempt));
                if (!sig.empty()) {
                    req->addHeader("X-SGRN-Signature", sig);
                }

                drogon::HttpResponsePtr response = co_await client->sendRequestCoro(req, 15.0);
                if (response) {
                    last_status = static_cast<int32_t>(response->statusCode());
                    if (last_status >= 200 && last_status < 400) {
                        SGRN_DEBUG("WebhookService", "Dispatched event '{}' to {} -> status {} (attempt {})", event_type, url, last_status,
                            attempt);
                        co_return;
                    }
                    last_error = fmt::format("HTTP {}", last_status);
                    // Non-retryable 4xx (except 429 Too Many Requests)
                    if (last_status >= 400 && last_status < 500 && last_status != 429) {
                        SGRN_WARN("WebhookService", "Webhook '{}' rejected by {} with {} — not retrying", event_type, url, last_status);
                        recordDeadLetter(
                            {url, event_type, trantor::Date::now().toFormattedString(false), attempt, last_status, last_error, body});
                        co_return;
                    }
                } else {
                    last_status = 0;
                    last_error = "null response";
                }
            } catch (const std::exception& e) {
                last_status = 0;
                last_error = e.what();
            }

            if (attempt < kMaxAttempts) {
                const double delay = kBackoffSeconds[attempt - 1];
                SGRN_WARN("WebhookService", "Webhook '{}' to {} failed ({}); retrying in {}s (attempt {}/{})", event_type, url, last_error,
                    delay, attempt, kMaxAttempts);
                co_await drogon::sleepCoro(drogon::app().getLoop(), delay);
            }
        }

        SGRN_ERROR("WebhookService", "DEAD_LETTER event '{}' to {} after {} attempts: {}", event_type, url, kMaxAttempts, last_error);
        recordDeadLetter({url, event_type, trantor::Date::now().toFormattedString(false), kMaxAttempts, last_status, last_error, body});
    });
}

void WebhookService::dispatchSerializedEvent(const std::string& organisation, const std::string& event_type, std::string payload_json) {
    drogon::async_run([this, organisation, event_type, payload_json = std::move(payload_json)]() -> Task<void> {
        try {
            Result<drogon::orm::DbClientPtr, BackendError> db_res = getDbClient();
            if (db_res.hasError())
                co_return;
            drogon::orm::DbClientPtr db = db_res.value();

            // Only deliver to webhooks that either have no event filter (events IS NULL)
            // or have explicitly subscribed to this event type.
            drogon::orm::Result rows = co_await db->execSqlCoro(kDispatchWebhooksQuery, organisation, event_type);

            WebhookEnvelope envelope{
                event_type, trantor::Date::now().toFormattedString(false), sgrn::json::RawJson{std::move(payload_json)}};
            Result<std::string, sgrn::json::JsonError> body_result = sgrn::json::write(envelope);
            if (body_result.hasError()) {
                SGRN_ERROR("WebhookService", "Failed to serialize '{}' envelope: {}", event_type, body_result.error().message);
                co_return;
            }
            std::string body = std::move(body_result).value();

            for (const WebhookDispatchRow& row : sgrn::orm::fromResult<WebhookDispatchRow, kDispatchWebhooksQuery>(rows)) {
                sendHttpRequest(row.url, row.secret.value_or(""), event_type, body);
            }
        } catch (const std::exception& e) {
            SGRN_ERROR("WebhookService", "Error dispatching webhook event: {}", e.what());
        }
    });
}

Task<std::vector<WebhookEndpoint>> WebhookService::getWebhooks(const std::string& organisation) {
    std::vector<WebhookEndpoint> result;
    Result<drogon::orm::DbClientPtr, BackendError> db_res = getDbClient();
    if (db_res.hasError())
        co_return result;
    drogon::orm::DbClientPtr db = db_res.value();

    drogon::orm::Result rows = co_await db->execSqlCoro(
        "SELECT id, organisation, url, secret, is_active, created_at FROM core.webhooks WHERE organisation = $1 ORDER BY id DESC",
        organisation);

    co_return sgrn::orm::fromResultByName<WebhookEndpoint>(rows);
}

Task<std::optional<WebhookEndpoint>> WebhookService::createWebhook(
    const std::string& organisation, const std::string& url, const std::string& secret, const std::vector<std::string>& events) {
    Result<drogon::orm::DbClientPtr, BackendError> db_res = getDbClient();
    if (db_res.hasError()) {
        co_return std::nullopt;
    }
    drogon::orm::DbClientPtr db = db_res.value();

    drogon::orm::Result rows = co_await db->execSqlCoro(kCreateWebhookQuery, organisation, url, secret);

    if (rows.empty()) {
        co_return std::nullopt;
    }
    const WebhookCreatedRow row = sgrn::orm::fromRowByName<WebhookCreatedRow>(rows[0]);
    WebhookEndpoint ep{.id = row.id,
        .organisation = organisation,
        .url = url,
        .secret = secret,
        .events = {},
        .is_active = true,
        .created_at = row.created_at};
    co_return ep;
}

Task<bool> WebhookService::deleteWebhook(const std::string& organisation, int32_t webhook_id) {
    Result<drogon::orm::DbClientPtr, BackendError> db_res = getDbClient();
    if (db_res.hasError()) {
        co_return false;
    }
    drogon::orm::DbClientPtr db = db_res.value();

    drogon::orm::Result res =
        co_await db->execSqlCoro("DELETE FROM core.webhooks WHERE organisation = $1 AND id = $2", organisation, webhook_id);
    co_return res.affectedRows() > 0;
}

} // namespace sgrn::datastore::services
