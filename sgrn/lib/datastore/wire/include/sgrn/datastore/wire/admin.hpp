#pragma once
// admin.hpp — admin-endpoint wire types shared by server and clients.

#include <sgrn/utils/glaze.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sgrn::datastore::admin
{

struct AdminUserEntry {
    int64_t id{0};
    std::string email{};
    std::string first_name{};
    std::string family_name{};
    std::string domain{};
    std::string status{};
};

struct ServiceEntry {
    int64_t id{0};
    std::string name{};
    std::string token{};
    bool is_active{false};
    std::string domain{};
    std::string created_at{};
};

struct ServiceCredentials {
    std::string message{};
    std::string token{};
    std::string token_secret{};
};

/// A freshly created user, as returned by POST /api/v1/admin/users/register.
struct RegisteredUser {
    int32_t id{0};
    std::string first_name;
    std::string family_name;
    std::string email;
    std::string role;
    std::string organisation;
    std::string status;
    std::string domain;
    std::string phone_number;
};

struct RegisterUserResponse {
    bool success{true};
    std::string message;
    RegisteredUser user;
};

struct NewUser {
    std::string first_name;
    std::string family_name;
    std::string email;
    std::string password;
    std::string phone_number;
    std::string organisation;
    std::string status;
    std::string domain;
};

struct NewService {
    std::string name;
    std::string organisation;
    std::string kind;
    std::string domain;
};

// ─── Live sessions (GET /api/v1/admin/metaprobe/sessions) ─────────────────

struct ActiveSession {
    std::string token;
    std::optional<int32_t> user_id;
    std::optional<int32_t> automated_service_id;
    std::string ip;
    std::string created_at;
    std::string expires_at;
    std::string actor_type;
    std::string actor_name;
};

// ─── Webhooks (/api/v1/admin/webhooks) ─────────────────────────────────────

struct Webhook {
    int32_t id{0};
    std::string organisation;
    std::string url;
    bool is_active{false};
    std::string created_at;
};

struct RegisterWebhookRequest {
    std::string url;
    std::string secret;
    std::vector<std::string> events{"user.signin", "user.signout", "service.signin"};
};

struct WebhookRegistration {
    int32_t id{0};
    std::string url;
    std::string organisation;
    std::string created_at;
};

// ─── Organisations (/api/v1/admin/organisations) ───────────────────────────

struct CreateOrganisationAdminPayload {
    std::string email;
    std::string first_name;
    std::string family_name;
    std::string password;
};

struct CreateOrganisationRequest {
    std::string name;
    std::optional<std::string> description;
    std::optional<std::string> domain;
    std::optional<int64_t> storage_limit;
    std::optional<int64_t> entry_count_limit;
    std::optional<CreateOrganisationAdminPayload> admin;
};

struct UpdateOrganisationRequest {
    std::optional<std::string> description;
    std::optional<std::string> domain;
    std::optional<std::string> status;
    std::optional<int64_t> storage_limit;
    std::optional<int64_t> entry_count_limit;
    std::optional<int32_t> rate_limit_rpm;
};

struct OrganisationRow {
    std::string name;
    std::optional<std::string> description;
    std::optional<std::string> domain;
    std::string status;
    int64_t total_virtual_size{0};
    std::optional<int64_t> storage_limit;
    int64_t total_entry_count{0};
    std::optional<int64_t> entry_count_limit;
    std::optional<int32_t> rate_limit_rpm;
};

struct OrganisationListResponse {
    std::vector<OrganisationRow> organisations;
};

struct OrganisationCreatedResponse {
    std::string organisation;
    std::optional<int32_t> admin_user_id;
};

// ─── Domains (/api/v1/admin/domains/{id}/rename|move) ──────────────────────

struct RenameDomainRequest {
    std::string name;
};

struct RenameDomainResponse {
    int32_t domain_id{0};
    std::string name;
};

struct MoveDomainRequest {
    std::optional<int32_t> parent_id;
};

struct MoveDomainResponse {
    int32_t domain_id{0};
    std::optional<int32_t> parent_id;
};

// ─── Lifecycle mutations (users & services) ────────────────────────────────

struct SetStatusRequest {
    std::string status;
};

struct ResetPasswordRequest {
    std::string new_password;
};

struct UpdateServiceMetadataRequest {
    std::optional<std::string> description;
    std::optional<sgrn::json::RawJson> metadata;
};

// ─── Quotas (/api/v1/admin/quotas/*) ───────────────────────────────────────

struct QuotaUpdateRequest {
    std::optional<std::optional<int64_t>> storage_limit;
    std::optional<std::optional<int64_t>> entry_count_limit;
    std::optional<std::optional<int32_t>> rate_limit_rpm;
    std::optional<std::optional<int64_t>> max_file_size_mb;
    std::optional<std::optional<int32_t>> preferred_chunk_size_mb;
    std::optional<std::optional<int32_t>> rate_limit_upload_rpm;
};

// ─── Audit Logs (/api/v1/admin/audit-logs*) ────────────────────────────────

struct AuditVerificationResponse {
    bool is_valid{false};
    int64_t total_rows{0};
    int64_t verified_checkpoints{0};
    std::string status;
    std::string message;
    std::optional<int64_t> first_broken_seq;
    std::optional<int64_t> first_broken_id;
};

struct AuditLogEntry {
    int64_t id{0};
    std::string organisation;
    std::string actor_type;
    std::optional<int32_t> actor_id;
    std::string actor_name;
    std::string action;
    std::string target_type;
    std::string target_id;
    std::string ip;
    std::string status;
    std::string created_at;
    sgrn::json::RawJson details{"{}"};
};

struct AuditLogsResponse {
    std::vector<AuditLogEntry> audit_logs;
    int32_t limit{0};
    int32_t offset{0};
};

struct AuditPurgeResponse {
    int64_t records_purged{0};
    int32_t older_than_days{0};
    std::string message;
};

} // namespace sgrn::datastore::admin
