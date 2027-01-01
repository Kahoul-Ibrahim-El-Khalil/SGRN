import { useState, useEffect, useCallback, useRef, lazy, Suspense } from "react";
import {
    Users,
    Settings,
    Shield,
    Search,
    RefreshCw,
    Database,
    SlidersHorizontal,
    KeyRound,
    BarChart3,
    Network,
    Building2,
} from "lucide-react";
import { PageLayout } from "@/components/PageLayout";
import { HelpLink } from "@/components/HelpLink";
import type { ContextualHelpKey } from "@/docs/docsCatalog";
import { fetchOrganisations, fetchDomains, fetchStatuses } from "@/pages/signin/backend";
import { UserConfigPanel } from "@/pages/admin/accounts_users";

const DomainConfigPanel = lazy(() => import("@/pages/admin/accounts_domains").then((t_m) => ({ default: t_m.DomainConfigPanel })));
const SystemConfigPanel = lazy(() => import("@/pages/admin/system_config"));
const PermissionsPanel = lazy(() => import("@/pages/admin/access"));
const AnalyticsPanel = lazy(() => import("@/pages/admin/analytics"));
const OrganisationsPanel = lazy(() => import("@/pages/admin/organisations").then((t_m) => ({ default: t_m.OrganisationsPanel })));
const IndexingQueuePanel = lazy(() => import("@/pages/admin/admin_indexing").then((t_m) => ({ default: t_m.IndexingQueuePanel })));
const QueryBuilderPanel = lazy(() => import("@/pages/admin/admin_query_builder").then((t_m) => ({ default: t_m.QueryBuilderPanel })));
const StorageCensusPanel = lazy(() => import("@/pages/admin/admin_storage_census").then((t_m) => ({ default: t_m.StorageCensusPanel })));
const AutomatedServicesPanel = lazy(() => import("@/pages/admin/admin_services").then((t_m) => ({ default: t_m.AutomatedServicesPanel })));
import { useQueryTab } from "@/pages/admin/hooks/useQueryTab";

import type { IdNamePair } from "@/types/IdNamePair";
import { AdminBackendApiEndpoints } from "@/backend/endpoints";
import { useEvent } from "@/contexts/EventContext";
import { authenticatedFetch, jsonBody, readBody } from "@/backend/api/fetcher";
import type { RegisterUserRequest } from "@sgrn/datastore/requests";
import { errorMessage } from "@/lib/errors";
import { useAuth } from "@/contexts/AuthContext";

// Utility hook for fetching dependencies
function useOrgDependencies(t_selected_org: string | null) {
    const [domains, setDomains] = useState<IdNamePair[]>([]);
    const [statuses, setStatuses] = useState<IdNamePair[]>([]);

    useEffect(() => {
        if (!t_selected_org) {
            setDomains([]);
            setStatuses([]);
            return;
        }
        // NOTE: domains are tenant-scoped server-side (session organisation);
        // the picker value only drives statuses here. Picking an organisation
        // outside your session shows your own domains; registration into it
        // then fails loudly at the server FK check.
        Promise.all([fetchDomains().then(setDomains), fetchStatuses(t_selected_org).then(setStatuses)]).catch(() => {
            setDomains([]);
            setStatuses([]);
        });
    }, [t_selected_org]);

    return { domains, statuses };
}

type RegistrationMode =
    | "user"
    | "domains"
    | "organisations"
    | "automated_service"
    | "query_builder"
    | "storage"
    | "system"
    | "permissions"
    | "analytics"
    | "indexing";

interface AdminNavItem {
    id: RegistrationMode;
    label: string;
    icon: React.ComponentType<{ size?: number; className?: string }>;
    platformOnly?: boolean;
}

const ADMIN_NAV_GROUPS: ReadonlyArray<{ group: string; items: ReadonlyArray<AdminNavItem> }> = [
    {
        group: "Identity & Access",
        items: [
            { id: "user", label: "Users", icon: Users },
            { id: "permissions", label: "Permissions", icon: KeyRound },
            { id: "domains", label: "Domains", icon: Network },
            { id: "organisations", label: "Organisations", icon: Building2, platformOnly: true },
        ],
    },
    {
        group: "Services & Storage",
        items: [
            { id: "automated_service", label: "Services", icon: Settings },
            { id: "storage", label: "Storage Admin", icon: Database },
            { id: "indexing", label: "Jobs & Tasks", icon: RefreshCw },
        ],
    },
    {
        group: "Observability & System",
        items: [
            { id: "analytics", label: "Analytics", icon: BarChart3 },
            { id: "query_builder", label: "Data Explorer", icon: Search },
            { id: "system", label: "System Config", icon: SlidersHorizontal, platformOnly: true },
        ],
    },
];

const ADMIN_HELP_TOPICS: Record<RegistrationMode, ContextualHelpKey> = {
    user: "adminUsers",
    domains: "adminDomains",
    organisations: "adminOrganisations",
    automated_service: "adminServices",
    query_builder: "adminAuditLogs",
    storage: "adminQuotas",
    system: "adminSystemConfig",
    permissions: "adminPermissions",
    analytics: "adminQuotas",
    indexing: "indexingSearch",
};

const ADMIN_MODES: readonly RegistrationMode[] = [
    "user",
    "domains",
    "organisations",
    "automated_service",
    "query_builder",
    "storage",
    "system",
    "permissions",
    "analytics",
    "indexing",
];

export default function AdminTab() {
    const { showEvent: show_event } = useEvent();
    const { user } = useAuth();
    const [mode, setMode] = useQueryTab<RegistrationMode>("tab", "user", ADMIN_MODES);
    const isPlatformAdmin = user?.is_platform_admin === true || user?.admin_level === 3;
    // Bumped after a registration so the UserConfigPanel remounts and refetches.
    const [user_refresh_key, setUserRefreshKey] = useState(0);

    // User State
    const [organisations, setOrganisations] = useState<IdNamePair[]>([]);
    const [selected_org, setSelectedOrg] = useState<string | null>(null);
    const { domains, statuses } = useOrgDependencies(selected_org);

    const [submitting, setSubmitting] = useState(false);
    const fetched_orgs_ref = useRef(false);

    useEffect(() => {
        if (fetched_orgs_ref.current) return;
        if (mode !== "user" && mode !== "automated_service") return;
        fetched_orgs_ref.current = true;
        fetchOrganisations().then(setOrganisations);
    }, [mode]);

    const handleOrgChange = useCallback((t_event: React.ChangeEvent<HTMLSelectElement>) => {
        setSelectedOrg(t_event.target.value || null);
    }, []);

    const handleRegisterUser = useCallback(
        async (t_event: React.FormEvent<HTMLFormElement>) => {
            t_event.preventDefault();
            const form = new FormData(t_event.currentTarget);
            const form_el = t_event.currentTarget;

            const payload: RegisterUserRequest = {
                first_name: form.get("first_name")?.toString().trim() || "",
                family_name: form.get("family_name")?.toString().trim() || "",
                email: form.get("email")?.toString().trim() || "",
                password: form.get("password")?.toString().trim() || "",
                phone_number: form.get("phone")?.toString().trim() || "",
                organisation: form.get("organisation")?.toString() || "",

                status: form.get("status")?.toString() || "",
                domain: form.get("domain")?.toString()?.trim() || "",
            };

            if (
                !payload.first_name ||
                !payload.family_name ||
                !payload.email ||
                !payload.password ||
                !payload.organisation ||
                !payload.status
            ) {
                show_event("warning", "Please fill in all required fields");
                return;
            }

            setSubmitting(true);
            try {
                const response = await authenticatedFetch(AdminBackendApiEndpoints.REGISTER_USER, {
                    method: "POST",
                    ...jsonBody<RegisterUserRequest>(payload),
                });
                const result = await readBody<{ message?: string }>(response);
                if (response.ok) {
                    show_event("success", `User ${payload.email} registered!`);
                    form_el.reset();
                    setSelectedOrg(null);
                    setUserRefreshKey((t_k) => t_k + 1);
                } else {
                    show_event("error", errorMessage(result, "Registration failed"));
                }
            } catch {
                show_event("error", "Server error");
            } finally {
                setSubmitting(false);
            }
        },
        [show_event],
    );

    const renderOptions = (t_items: IdNamePair[]) =>
        t_items.map((t_item) => (
            <option key={t_item.id} value={t_item.name}>
                {t_item.name}
            </option>
        ));

    return (
        <PageLayout>
            <div className="reg-layout admin-shell">
                <div className="reg-card">
                    <div className="admin-workspace">
                        <aside className="admin-sidebar" aria-label="Admin sections">
                            {ADMIN_NAV_GROUPS.map((t_grp) => {
                                const visible_items = t_grp.items.filter((t_it) => !t_it.platformOnly || isPlatformAdmin);
                                if (visible_items.length === 0) return null;
                                return (
                                    <div key={t_grp.group} className="admin-nav-group">
                                        <div className="admin-nav-group-label">{t_grp.group}</div>
                                        {visible_items.map((t_it) => {
                                            const Icon = t_it.icon;
                                            return (
                                                <button
                                                    key={t_it.id}
                                                    type="button"
                                                    className={`admin-nav-btn ${mode === t_it.id ? "admin-nav-btn-active" : ""}`}
                                                    onClick={() => setMode(t_it.id)}
                                                >
                                                    <Icon size={15} />
                                                    <span>{t_it.label}</span>
                                                </button>
                                            );
                                        })}
                                    </div>
                                );
                            })}
                        </aside>
                        <div className="admin-main">
                            {(() => {
                                const active_item = ADMIN_NAV_GROUPS.flatMap((t_g) => t_g.items).find((t_it) => t_it.id === mode);
                                const ActiveIcon = active_item?.icon ?? Shield;
                                return (
                                    <div className="reg-header flex items-center justify-between gap-2">
                                        <div className="flex items-center gap-2">
                                            <ActiveIcon size={20} className="text-primary" />
                                            <h2 className="reg-title">{active_item?.label ?? "Admin"}</h2>
                                        </div>
                                        <HelpLink topic={ADMIN_HELP_TOPICS[mode]} label="Docs" compact={false} />
                                    </div>
                                );
                            })()}

                            {mode === "user" && (
                                <>
                                    <form onSubmit={handleRegisterUser} className="reg-form">
                                        <div className="reg-input-group">
                                            <input
                                                name="first_name"
                                                placeholder="First name *"
                                                className="input-desktop"
                                                required
                                                maxLength={64}
                                            />
                                            <input
                                                name="family_name"
                                                placeholder="Family name *"
                                                className="input-desktop"
                                                required
                                                maxLength={64}
                                            />
                                        </div>
                                        <div className="reg-input-group">
                                            <input
                                                name="email"
                                                type="email"
                                                placeholder="Email address *"
                                                className="input-desktop"
                                                required
                                                maxLength={128}
                                            />
                                            <input name="phone" type="tel" placeholder="Terminal number" className="input-desktop" />
                                        </div>
                                        <div className="reg-input-group">
                                            <input
                                                name="password"
                                                type="password"
                                                placeholder="Initial access key *"
                                                className="input-desktop"
                                                required
                                            />
                                            <select
                                                name="organisation"
                                                className="input-desktop"
                                                defaultValue=""
                                                onChange={handleOrgChange}
                                                required
                                            >
                                                <option value="" disabled>
                                                    Select organisation *
                                                </option>
                                                {renderOptions(organisations)}
                                            </select>
                                        </div>
                                        <div className="reg-input-group-3">
                                            <select
                                                name="status"
                                                className="input-desktop"
                                                defaultValue=""
                                                required
                                                disabled={!selected_org}
                                            >
                                                <option value="" disabled>
                                                    User status *
                                                </option>
                                                {renderOptions(statuses)}
                                            </select>
                                            <select
                                                name="domain"
                                                className="input-desktop"
                                                defaultValue=""
                                                required
                                                disabled={!selected_org}
                                            >
                                                <option value="" disabled>
                                                    Network domain *
                                                </option>
                                                {renderOptions(domains)}
                                            </select>
                                            <button type="submit" className="btn-desktop-primary" disabled={submitting || !selected_org}>
                                                {submitting ? "Processing..." : "Register User"}
                                            </button>
                                        </div>
                                    </form>

                                    <UserConfigPanel key={user_refresh_key} />
                                </>
                            )}

                            <Suspense fallback={<div className="p-6 text-sm text-muted-foreground">Loading panel…</div>}>
                                {mode === "domains" && <DomainConfigPanel />}

                                {mode === "organisations" && isPlatformAdmin && <OrganisationsPanel />}

                                {mode === "automated_service" && (
                                    <AutomatedServicesPanel
                                        organisations={organisations}
                                        domains={domains}
                                        selectedOrg={selected_org}
                                        onOrgChange={handleOrgChange}
                                    />
                                )}

                                {mode === "query_builder" && <QueryBuilderPanel />}

                                {mode === "storage" && <StorageCensusPanel isPlatformAdmin={isPlatformAdmin} />}

                                {mode === "system" && isPlatformAdmin && <SystemConfigPanel />}

                                {mode === "permissions" && <PermissionsPanel />}

                                {mode === "analytics" && <AnalyticsPanel />}
                                {mode === "indexing" && <IndexingQueuePanel />}
                            </Suspense>

                            <p className="reg-footer">* Required fields</p>
                        </div>
                    </div>
                </div>
            </div>
        </PageLayout>
    );
}
