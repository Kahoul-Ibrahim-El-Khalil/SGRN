import { useState, useCallback, useEffect } from "react";
import { Check, Copy, Loader2, RefreshCw, Save, Trash2 } from "lucide-react";
import { useEvent } from "@/contexts/EventContext";
import { AdminBackendApiEndpoints } from "@/backend/endpoints";
import { mbToBytes, updateQuota } from "@/backend/api/governance";
import { authenticatedFetch, jsonBody, rawJson, readBody, type ApiErrorBody } from "@/backend/api/fetcher";
import type {
    RegisterAutomatedServiceRequest,
    RotateAutomatedServiceTokenRequest,
    SetStatusRequest,
    UpdateAutomatedServiceMetadataRequest,
} from "@sgrn/datastore/requests";
import type { ServiceRotationResponse, ServiceRegistrationResponse } from "@sgrn/types";
import type { IdNamePair } from "@/types/IdNamePair";
import { errorMessage } from "@/lib/errors";

interface AutomatedServiceListEntry {
    id: number;
    name: string;
    token: string;
    description: string | null;
    metadata: Record<string, unknown>;
    is_active: boolean;
    status: string;
    domain: string;
    created_at: string;
}

interface AutomatedServiceCredentials {
    token: string | null;
    secret: string | null;
    statusLabel: string;
}
const INITIAL_AUTOMATED_SERVICE_CREDENTIALS: AutomatedServiceCredentials = { token: null, secret: null, statusLabel: "" };

interface ServiceMetaState {
    drafts: Record<number, { meta: string; description: string }>;
    savingId: number | null;
    savingStatusId: number | null;
    armingDeleteId: number | null;
    deletingId: number | null;
}
const INITIAL_SERVICE_META_STATE: ServiceMetaState = {
    drafts: {},
    savingId: null,
    savingStatusId: null,
    armingDeleteId: null,
    deletingId: null,
};

interface ServiceQuotaState {
    drafts: Record<number, { storageMb: string; entries: string }>;
    savingId: number | null;
}
const INITIAL_SERVICE_QUOTA_STATE: ServiceQuotaState = { drafts: {}, savingId: null };

interface AutomatedServicesPanelProps {
    organisations: IdNamePair[];
    domains: IdNamePair[];
    selectedOrg: string | null;
    onOrgChange: (t_event: React.ChangeEvent<HTMLSelectElement>) => void;
}

export function AutomatedServicesPanel({ organisations, domains, selectedOrg, onOrgChange }: AutomatedServicesPanelProps) {
    const { showEvent } = useEvent();
    const [svcCredentials, setSvcCredentials] = useState<AutomatedServiceCredentials>(INITIAL_AUTOMATED_SERVICE_CREDENTIALS);
    const patchSvcCredentials = useCallback(
        (t_patch: Partial<AutomatedServiceCredentials>) => setSvcCredentials((prev) => ({ ...prev, ...t_patch })),
        [],
    );
    const [automatedServices, setAutomatedServices] = useState<AutomatedServiceListEntry[]>([]);
    const [automatedServiceListError, setAutomatedServiceListError] = useState<string | null>(null);
    const [loadingAutomatedServices, setLoadingAutomatedServices] = useState(false);
    const [rotatingAutomatedServiceId, setRotatingAutomatedServiceId] = useState<number | null>(null);
    const [serviceMeta, setServiceMeta] = useState<ServiceMetaState>(INITIAL_SERVICE_META_STATE);
    const patchServiceMeta = useCallback((t_patch: Partial<ServiceMetaState>) => setServiceMeta((prev) => ({ ...prev, ...t_patch })), []);
    const [serviceQuota, setServiceQuota] = useState<ServiceQuotaState>(INITIAL_SERVICE_QUOTA_STATE);
    const patchServiceQuota = useCallback(
        (t_patch: Partial<ServiceQuotaState>) => setServiceQuota((prev) => ({ ...prev, ...t_patch })),
        [],
    );
    const [submitting, setSubmitting] = useState(false);

    const fetchAutomatedServices = useCallback(async () => {
        setAutomatedServiceListError(null);
        setLoadingAutomatedServices(true);
        try {
            const response = await authenticatedFetch(AdminBackendApiEndpoints.LIST_AUTOMATED_SERVICES);
            if (!response.ok) {
                throw new Error("Failed to load automated services");
            }
            const payload = await readBody<AutomatedServiceListEntry[]>(response);
            if (!Array.isArray(payload)) {
                throw new Error("Unexpected automated service list format");
            }
            const parsed: AutomatedServiceListEntry[] = payload.map((entry) => {
                let metadata: Record<string, unknown> = {};
                if (typeof entry.metadata === "object" && entry.metadata !== null) {
                    metadata = entry.metadata as Record<string, unknown>;
                } else if (typeof entry.metadata === "string" && entry.metadata) {
                    try {
                        const parsed_meta: unknown = JSON.parse(entry.metadata);
                        if (typeof parsed_meta === "object" && parsed_meta !== null) {
                            metadata = parsed_meta as Record<string, unknown>;
                        }
                    } catch {
                        metadata = {};
                    }
                }
                return {
                    id: Number(entry.id) || 0,
                    name: String(entry.name || "Unknown"),
                    token: String(entry.token || ""),
                    description: entry.description == null ? null : String(entry.description),
                    metadata,
                    is_active: String(entry.status || "") === "active",
                    status: String(entry.status || "active"),
                    domain: String(entry.domain || ""),
                    created_at: String(entry.created_at || ""),
                };
            });
            setAutomatedServices(parsed);
            setServiceMeta(INITIAL_SERVICE_META_STATE);
            setServiceQuota(INITIAL_SERVICE_QUOTA_STATE);
        } catch (error) {
            console.error("Failed to fetch automated services:", error);
            showEvent("error", "Unable to load automated service roster");
            setAutomatedServiceListError("Unable to load automated service roster");
        } finally {
            setLoadingAutomatedServices(false);
        }
    }, [showEvent]);

    useEffect(() => {
        void fetchAutomatedServices();
    }, [fetchAutomatedServices]);

    const rotateAutomatedServiceToken = useCallback(
        async (svcId: number, svcName: string) => {
            setRotatingAutomatedServiceId(svcId);
            try {
                const response = await authenticatedFetch(AdminBackendApiEndpoints.ROTATE_AUTOMATED_SERVICE_TOKEN, {
                    method: "POST",
                    ...jsonBody<RotateAutomatedServiceTokenRequest>({ automated_service_id: svcId }),
                });
                const payload = await readBody<ServiceRotationResponse>(response);
                if (!response.ok) {
                    throw new Error(payload.error || "Rotation failed");
                }
                patchSvcCredentials({
                    token: payload.token,
                    secret: payload.token_secret,
                    statusLabel: `Credentials rotated for ${svcName}`,
                });
                showEvent("success", `Service ${svcName} tokens rotated`);
                void fetchAutomatedServices();
            } catch (error) {
                console.error("Rotation failed:", error);
                showEvent("error", "Unable to rotate automated service token");
            } finally {
                setRotatingAutomatedServiceId(null);
            }
        },
        [fetchAutomatedServices, patchSvcCredentials, showEvent],
    );

    const serviceMetaDraftFor = useCallback(
        (t_svc: AutomatedServiceListEntry): { meta: string; description: string } =>
            serviceMeta.drafts[t_svc.id] ?? { meta: JSON.stringify(t_svc.metadata, null, 2), description: t_svc.description ?? "" },
        [serviceMeta.drafts],
    );

    const setServiceMetaDraft = useCallback((t_svc: AutomatedServiceListEntry, t_patch: Partial<{ meta: string; description: string }>) => {
        setServiceMeta((prev) => ({
            ...prev,
            drafts: {
                ...prev.drafts,
                [t_svc.id]: {
                    ...(prev.drafts[t_svc.id] ?? {
                        meta: JSON.stringify(t_svc.metadata, null, 2),
                        description: t_svc.description ?? "",
                    }),
                    ...t_patch,
                },
            },
        }));
    }, []);

    const saveServiceMetadata = useCallback(
        async (t_svc: AutomatedServiceListEntry) => {
            const draft = serviceMeta.drafts[t_svc.id] ?? {
                meta: JSON.stringify(t_svc.metadata, null, 2),
                description: t_svc.description ?? "",
            };
            let parsed: unknown;
            try {
                parsed = JSON.parse(draft.meta || "{}");
            } catch {
                showEvent("error", `Metadata for ${t_svc.name} must be valid JSON`);
                return;
            }
            if (typeof parsed !== "object" || parsed === null || Array.isArray(parsed)) {
                showEvent("error", "Metadata must be a JSON object");
                return;
            }
            patchServiceMeta({ savingId: t_svc.id });
            try {
                const response = await authenticatedFetch(AdminBackendApiEndpoints.UPDATE_AUTOMATED_SERVICE_METADATA(t_svc.id), {
                    method: "PATCH",
                    ...jsonBody<UpdateAutomatedServiceMetadataRequest>({
                        metadata: rawJson(parsed),
                        description: draft.description,
                    }),
                });
                const payload = await readBody<ApiErrorBody>(response, {});
                if (!response.ok) {
                    throw new Error(payload.error || `Failed to update metadata (HTTP ${response.status})`);
                }
                showEvent("success", `Configuration updated for ${t_svc.name}`);
                await fetchAutomatedServices();
            } catch (error: unknown) {
                console.error("Metadata update failed:", error);
                showEvent("error", errorMessage(error, "Unable to update service metadata"));
            } finally {
                patchServiceMeta({ savingId: null });
            }
        },
        [serviceMeta.drafts, patchServiceMeta, fetchAutomatedServices, showEvent],
    );

    const setServiceStatus = useCallback(
        async (t_svc: AutomatedServiceListEntry, t_status: string) => {
            patchServiceMeta({ savingStatusId: t_svc.id });
            try {
                const response = await authenticatedFetch(AdminBackendApiEndpoints.AUTOMATED_SERVICE_STATUS(t_svc.id), {
                    method: "PATCH",
                    ...jsonBody<SetStatusRequest>({ status: t_status }),
                });
                const payload = await readBody<ApiErrorBody>(response, {});
                if (!response.ok) {
                    throw new Error(payload.error || `Failed to set status (HTTP ${response.status})`);
                }
                showEvent("success", `${t_svc.name} is now ${t_status}`);
                await fetchAutomatedServices();
            } catch (error: unknown) {
                console.error("Status update failed:", error);
                showEvent("error", errorMessage(error, "Unable to set service status"));
            } finally {
                patchServiceMeta({ savingStatusId: null });
            }
        },
        [patchServiceMeta, fetchAutomatedServices, showEvent],
    );

    const serviceQuotaDraftFor = useCallback(
        (t_svc: AutomatedServiceListEntry): { storageMb: string; entries: string } =>
            serviceQuota.drafts[t_svc.id] ?? { storageMb: "", entries: "" },
        [serviceQuota.drafts],
    );

    const setServiceQuotaDraft = useCallback(
        (t_svc: AutomatedServiceListEntry, t_patch: Partial<{ storageMb: string; entries: string }>) => {
            setServiceQuota((prev) => ({
                ...prev,
                drafts: { ...prev.drafts, [t_svc.id]: { ...(prev.drafts[t_svc.id] ?? { storageMb: "", entries: "" }), ...t_patch } },
            }));
        },
        [],
    );

    const saveServiceQuota = useCallback(
        async (t_svc: AutomatedServiceListEntry) => {
            const draft = serviceQuota.drafts[t_svc.id] ?? { storageMb: "", entries: "" };
            if (draft.storageMb.trim() === "" && draft.entries.trim() === "") {
                showEvent("warning", "Enter a storage cap (MB) and/or an entry cap to apply");
                return;
            }
            let storageBytes: number | undefined;
            if (draft.storageMb.trim() !== "") {
                const bytes = mbToBytes(draft.storageMb);
                if (bytes === null) {
                    showEvent("error", "Storage cap must be a non-negative MB value");
                    return;
                }
                storageBytes = bytes;
            }
            let entries: number | undefined;
            if (draft.entries.trim() !== "") {
                const n = Number(draft.entries);
                if (!Number.isInteger(n) || n < 0) {
                    showEvent("error", "Entry cap must be a non-negative integer");
                    return;
                }
                entries = n;
            }
            patchServiceQuota({ savingId: t_svc.id });
            try {
                const res = await updateQuota({
                    kind: "service",
                    id: t_svc.id,
                    storage_limit_bytes: storageBytes,
                    entry_count_limit: entries,
                });
                if (res.error) {
                    throw new Error(res.error);
                }
                showEvent("success", `Quota updated for ${t_svc.name}`);
                setServiceQuota((prev) => ({ ...prev, drafts: { ...prev.drafts, [t_svc.id]: { storageMb: "", entries: "" } } }));
            } catch (error: unknown) {
                console.error("Service quota update failed:", error);
                showEvent("error", errorMessage(error, "Unable to update service quota"));
            } finally {
                patchServiceQuota({ savingId: null });
            }
        },
        [serviceQuota.drafts, patchServiceQuota, showEvent],
    );

    const deleteService = useCallback(
        async (t_svc: AutomatedServiceListEntry) => {
            if (serviceMeta.armingDeleteId !== t_svc.id) {
                patchServiceMeta({ armingDeleteId: t_svc.id });
                return;
            }
            patchServiceMeta({ armingDeleteId: null, deletingId: t_svc.id });
            try {
                const response = await authenticatedFetch(AdminBackendApiEndpoints.AUTOMATED_SERVICE_ITEM(t_svc.id), {
                    method: "DELETE",
                });
                const payload = await readBody<ApiErrorBody>(response, {});
                if (!response.ok) {
                    throw new Error(payload.error || `Failed to delete service (HTTP ${response.status})`);
                }
                showEvent("success", `Service ${t_svc.name} deleted`);
                await fetchAutomatedServices();
            } catch (error: unknown) {
                console.error("Service delete failed:", error);
                showEvent("error", errorMessage(error, "Unable to delete service"));
            } finally {
                patchServiceMeta({ deletingId: null });
            }
        },
        [serviceMeta.armingDeleteId, patchServiceMeta, fetchAutomatedServices, showEvent],
    );

    const handleRegisterAutomatedService = useCallback(
        async (t_event: React.FormEvent<HTMLFormElement>) => {
            t_event.preventDefault();
            const form = new FormData(t_event.currentTarget);
            const formEl = t_event.currentTarget;

            const serviceKind = form.get("service_kind")?.toString().trim() || "";
            const payload: RegisterAutomatedServiceRequest = {
                name: form.get("service_name")?.toString().trim() || "",
                organisation: form.get("organisation")?.toString() || "",
                metadata: rawJson(serviceKind ? { kind: serviceKind } : {}),
                domain: form.get("domain")?.toString()?.trim() || "",
            };

            if (!payload.name) {
                showEvent("warning", "Please fill in the service name");
                return;
            }

            const storageCapRaw = form.get("storage_cap_mb")?.toString().trim() || "";
            if (storageCapRaw) {
                const storageBytes = mbToBytes(storageCapRaw);
                if (storageBytes === null) {
                    showEvent("error", "Storage cap must be a non-negative MB value");
                    return;
                }
                payload.storage_limit = storageBytes;
            }

            setSubmitting(true);
            setSvcCredentials(INITIAL_AUTOMATED_SERVICE_CREDENTIALS);

            try {
                const response = await authenticatedFetch(AdminBackendApiEndpoints.REGISTER_AUTOMATED_SERVICE, {
                    method: "POST",
                    ...jsonBody<RegisterAutomatedServiceRequest>(payload),
                });
                const result = await readBody<ServiceRegistrationResponse>(response);
                if (response.ok) {
                    showEvent("success", `Service ${payload.name} registered!`);
                    patchSvcCredentials({
                        token: result.token,
                        secret: result.token_secret,
                        statusLabel: `Service ${payload.name} credentials ready`,
                    });
                    void fetchAutomatedServices();
                    formEl.reset();
                } else {
                    showEvent("error", result.message || result.error || "Registration failed");
                }
            } catch {
                showEvent("error", "Server error");
            } finally {
                setSubmitting(false);
            }
        },
        [showEvent, patchSvcCredentials, fetchAutomatedServices],
    );

    const copyToClipboard = (text: string) => {
        navigator.clipboard.writeText(text);
        showEvent("success", "Copied to clipboard");
    };

    const renderOptions = (t_items: IdNamePair[]) =>
        t_items.map((t_item) => (
            <option key={t_item.id} value={t_item.name}>
                {t_item.name}
            </option>
        ));

    return (
        <>
            <form onSubmit={handleRegisterAutomatedService} className="reg-form">
                <div className="reg-input-group">
                    <input name="service_name" placeholder="Service identifier *" className="input-desktop" required />
                    <select name="organisation" className="input-desktop" defaultValue="" onChange={onOrgChange} required>
                        <option value="" disabled>
                            Select organisation *
                        </option>
                        {renderOptions(organisations)}
                    </select>
                </div>
                <div className="reg-input-group-3">
                    <select name="service_kind" className="input-desktop" defaultValue="">
                        <option value="" disabled>
                            Service classification
                        </option>
                        <option value="plc">PLC (S7/OPC-UA)</option>
                        <option value="service">C++ Industrial Module</option>
                        <option value="integration">External Cloud Hub</option>
                    </select>
                    <select name="domain" className="input-desktop" defaultValue="" required disabled={!selectedOrg}>
                        <option value="" disabled>
                            Network domain *
                        </option>
                        {renderOptions(domains)}
                    </select>
                    <input
                        name="storage_cap_mb"
                        className="input-desktop w-44"
                        type="number"
                        min={0}
                        step="any"
                        placeholder="Storage cap (MB, opt.)"
                    />
                    <button type="submit" className="btn-desktop-primary" disabled={submitting}>
                        {submitting ? "Initializing..." : "Provision Service"}
                    </button>
                </div>
            </form>

            {svcCredentials.token && (
                <div className="credentials-card">
                    <div className="credentials-header">
                        <Check size={16} /> {svcCredentials.statusLabel}
                    </div>
                    <div className="credential-field">
                        <label>Token</label>
                        <div className="credential-value">
                            <code>{svcCredentials.token}</code>
                            <button onClick={() => copyToClipboard(svcCredentials.token!)}>
                                <Copy size={14} />
                            </button>
                        </div>
                    </div>
                    {svcCredentials.secret && (
                        <div className="credential-field">
                            <label>Secret</label>
                            <div className="credential-value">
                                <code>{svcCredentials.secret}</code>
                                <button onClick={() => copyToClipboard(svcCredentials.secret!)}>
                                    <Copy size={14} />
                                </button>
                            </div>
                        </div>
                    )}
                </div>
            )}

            <div className="roster-container">
                <div className="roster-toolbar">
                    <h3 className="roster-title">Service Inventory</h3>
                    <button onClick={fetchAutomatedServices} className="btn-desktop">
                        <RefreshCw size={14} className={loadingAutomatedServices ? "drive-spin" : ""} />
                    </button>
                </div>
                {automatedServiceListError && <div className="admin-service-error">{automatedServiceListError}</div>}
                <div className="panel">
                    <table className="datagrid-industrial">
                        <thead>
                            <tr>
                                <th>Identifier</th>
                                <th>Domain</th>
                                <th>Token Reference</th>
                                <th>Status</th>
                                <th>Metadata (JSON)</th>
                                <th>Quota Caps</th>
                                <th className="text-right">Operations</th>
                            </tr>
                        </thead>
                        <tbody>
                            {automatedServices.map((svc) => (
                                <tr key={svc.id}>
                                    <td className="admin-cell-bold">{svc.name}</td>
                                    <td className="admin-cell-primary">{svc.domain || "Global"}</td>
                                    <td className="admin-cell-token">{svc.token}</td>
                                    <td>
                                        <div className="flex items-center gap-2">
                                            <select
                                                className="input-desktop w-36"
                                                value={svc.status}
                                                disabled={serviceMeta.savingStatusId === svc.id}
                                                onChange={(e) => setServiceStatus(svc, e.target.value)}
                                                title="Operational status — non-active services lose credential access immediately"
                                            >
                                                <option value="active">Active</option>
                                                <option value="degraded">Degraded</option>
                                                <option value="maintenance">Maintenance</option>
                                                <option value="offline">Offline</option>
                                            </select>
                                            {serviceMeta.savingStatusId === svc.id && <Loader2 size={14} className="drive-spin" />}
                                        </div>
                                    </td>
                                    <td>
                                        <div className="flex items-start gap-2">
                                            <div className="flex flex-col gap-1">
                                                <input
                                                    className="input-desktop admin-input-fixed-220"
                                                    placeholder="Description"
                                                    maxLength={256}
                                                    value={serviceMetaDraftFor(svc).description}
                                                    onChange={(e) => setServiceMetaDraft(svc, { description: e.target.value })}
                                                />
                                                <textarea
                                                    className="input-desktop font-mono admin-input-wide"
                                                    rows={2}
                                                    value={serviceMetaDraftFor(svc).meta}
                                                    onChange={(e) => setServiceMetaDraft(svc, { meta: e.target.value })}
                                                    spellCheck={false}
                                                />
                                            </div>
                                            <button
                                                className="btn-desktop h-7 px-3"
                                                onClick={() => saveServiceMetadata(svc)}
                                                disabled={serviceMeta.savingId === svc.id}
                                                title="Save description + metadata (merged into the service record)"
                                            >
                                                {serviceMeta.savingId === svc.id ? (
                                                    <Loader2 size={14} className="drive-spin" />
                                                ) : (
                                                    <Save size={14} />
                                                )}
                                            </button>
                                        </div>
                                    </td>
                                    <td>
                                        <div className="flex items-start gap-2">
                                            <input
                                                className="input-desktop w-24"
                                                type="number"
                                                min={0}
                                                step="any"
                                                placeholder="MB"
                                                title="Storage cap in MB — empty = unchanged"
                                                value={serviceQuotaDraftFor(svc).storageMb}
                                                onChange={(e) => setServiceQuotaDraft(svc, { storageMb: e.target.value })}
                                            />
                                            <input
                                                className="input-desktop w-20"
                                                type="number"
                                                min={0}
                                                step={1}
                                                placeholder="Entries"
                                                title="Entry count cap — empty = unchanged"
                                                value={serviceQuotaDraftFor(svc).entries}
                                                onChange={(e) => setServiceQuotaDraft(svc, { entries: e.target.value })}
                                            />
                                            <button
                                                className="btn-desktop h-7 px-3"
                                                onClick={() => saveServiceQuota(svc)}
                                                disabled={serviceQuota.savingId === svc.id}
                                                title="Apply quota caps (empty fields are left unchanged)"
                                            >
                                                {serviceQuota.savingId === svc.id ? (
                                                    <Loader2 size={14} className="drive-spin" />
                                                ) : (
                                                    <Save size={14} />
                                                )}
                                            </button>
                                        </div>
                                    </td>
                                    <td>
                                        <div className="admin-actions-right">
                                            <button
                                                className="btn-desktop h-7 px-3"
                                                onClick={() => rotateAutomatedServiceToken(svc.id, svc.name)}
                                                disabled={rotatingAutomatedServiceId === svc.id}
                                            >
                                                {rotatingAutomatedServiceId === svc.id ? "Rotating..." : "Rotate Key"}
                                            </button>
                                            <button
                                                className={`btn-desktop h-7 px-3 ${
                                                    serviceMeta.armingDeleteId === svc.id ? "btn-desktop-primary btn-desktop--danger" : ""
                                                }`}
                                                onClick={() => deleteService(svc)}
                                                onBlur={() => {
                                                    if (serviceMeta.armingDeleteId === svc.id) patchServiceMeta({ armingDeleteId: null });
                                                }}
                                                disabled={serviceMeta.deletingId === svc.id}
                                                title="Soft-delete this service and revoke its credentials"
                                            >
                                                {serviceMeta.deletingId === svc.id ? (
                                                    <Loader2 size={14} className="drive-spin" />
                                                ) : serviceMeta.armingDeleteId === svc.id ? (
                                                    "Confirm Delete"
                                                ) : (
                                                    <Trash2 size={14} />
                                                )}
                                            </button>
                                        </div>
                                    </td>
                                </tr>
                            ))}
                        </tbody>
                    </table>
                </div>
            </div>
            <div className="query-help">
                <strong>Service Configuration:</strong> status, metadata and quota caps are edited inline and apply immediately. Non-
                <em>active</em> statuses (degraded / maintenance / offline) revoke the service's credentials instantly; <em>active</em>{" "}
                restores access with the same key. Empty quota fields are left unchanged — to lift a cap entirely (unlimited), use{" "}
                <em>Storage Admin → Quotas → Services</em>, which also shows live usage against each cap.
            </div>
        </>
    );
}
