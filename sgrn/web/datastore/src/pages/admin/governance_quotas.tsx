import { useState, useCallback } from "react";
import { Loader2, Search, Save } from "lucide-react";
import { useEvent } from "@/contexts/EventContext";
import { fetchQuotas, updateQuota, bytesToMb, mbToBytes, type QuotaKind, type QuotaRow } from "@/backend/api/governance";

interface QuotaDraft {
    storageMb: string;
    storageUnlimited: boolean;
    entries: string;
    entriesUnlimited: boolean;
    maxFileMb: string;
    chunkMb: string;
    uploadRpm: string;
    rateRpm: string;
}

function draftKey(t_row: QuotaRow, t_kind: QuotaKind): string {
    if (t_kind === "organisation") return `org:${t_row.name}`;
    return `${t_kind}:${t_row.id}`;
}

// Column applicability per quota kind — the backend silently ignores
// fields outside the first N quota columns for a kind, so the UI hides
// them instead of letting the user type values that never persist.
const KIND_COLUMNS: Record<QuotaKind, { maxFile: boolean; chunk: boolean; uploadRpm: boolean; rateRpm: boolean }> = {
    user: { maxFile: true, chunk: true, uploadRpm: true, rateRpm: true },
    service: { maxFile: true, chunk: true, uploadRpm: true, rateRpm: true },
    organisation: { maxFile: false, chunk: false, uploadRpm: false, rateRpm: true },
    domain: { maxFile: false, chunk: false, uploadRpm: false, rateRpm: false },
};

const KIND_LABEL: Record<QuotaKind, string> = {
    user: "EMAIL",
    service: "SERVICE",
    organisation: "ORGANISATION",
    domain: "DOMAIN",
};

export function QuotasPanel() {
    const { showEvent: show_event } = useEvent();
    const [kind, setKind] = useState<QuotaKind>("user");
    const [search, setSearch] = useState("");
    const [rows, setRows] = useState<QuotaRow[]>([]);
    const [loading, setLoading] = useState(false);
    const [drafts, setDrafts] = useState<Record<string, QuotaDraft>>({});
    const [saving_key, setSavingKey] = useState<string | null>(null);

    const load = useCallback(async () => {
        setLoading(true);
        setDrafts({});
        try {
            const result = await fetchQuotas(kind, search);
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to load quotas");
            }
            setRows(result.data.rows);
        } catch (error) {
            console.error("Failed to fetch quotas:", error);
            show_event("error", "Unable to load quota ledger");
        } finally {
            setLoading(false);
        }
    }, [kind, search, show_event]);

    const draftFor = (t_row: QuotaRow): QuotaDraft => {
        const key = draftKey(t_row, kind);
        return (
            drafts[key] ?? {
                storageMb: bytesToMb(t_row.storage_limit_bytes),
                storageUnlimited: t_row.storage_limit_bytes === null,
                entries: t_row.entry_count_limit === null ? "" : String(t_row.entry_count_limit),
                entriesUnlimited: t_row.entry_count_limit === null,
                maxFileMb: t_row.max_file_size_mb === null || t_row.max_file_size_mb === undefined ? "" : String(t_row.max_file_size_mb),
                chunkMb:
                    t_row.preferred_chunk_size_mb === null || t_row.preferred_chunk_size_mb === undefined
                        ? ""
                        : String(t_row.preferred_chunk_size_mb),
                uploadRpm:
                    t_row.rate_limit_upload_rpm === null || t_row.rate_limit_upload_rpm === undefined
                        ? ""
                        : String(t_row.rate_limit_upload_rpm),
                rateRpm: t_row.rate_limit_rpm === null || t_row.rate_limit_rpm === undefined ? "" : String(t_row.rate_limit_rpm),
            }
        );
    };

    const setDraft = (t_row: QuotaRow, t_patch: Partial<QuotaDraft>) => {
        const key = draftKey(t_row, kind);
        setDrafts((t_d) => ({ ...t_d, [key]: { ...draftFor(t_row), ...t_patch } }));
    };

    const handleSave = useCallback(
        async (t_row: QuotaRow) => {
            const key = draftKey(t_row, kind);
            const draft: QuotaDraft = drafts[key] ?? draftFor(t_row);
            const cols = KIND_COLUMNS[kind];
            const storage_mb = mbToBytes(draft.storageMb);
            if (!draft.storageUnlimited && storage_mb === null) {
                show_event("error", "Storage cap must be a non-negative MB value or unlimited");
                return;
            }
            let entries_val: number | null = null;
            if (!draft.entriesUnlimited) {
                if (draft.entries.trim() === "" || !Number.isInteger(Number(draft.entries)) || Number(draft.entries) < 0) {
                    show_event("error", "Entry cap must be a non-negative integer or unlimited");
                    return;
                }
                entries_val = Number(draft.entries);
            }

            const parseNullableNum = (t_v: string): number | null => {
                const trimmed = t_v.trim();
                if (!trimmed) return null;
                const n = Number(trimmed);
                return Number.isFinite(n) && n >= 0 ? Math.floor(n) : null;
            };

            setSavingKey(key);
            try {
                const body: {
                    kind: QuotaKind;
                    id?: number;
                    name?: string;
                    storage_limit_bytes?: number | null;
                    entry_count_limit?: number | null;
                    max_file_size_mb?: number | null;
                    preferred_chunk_size_mb?: number | null;
                    rate_limit_upload_rpm?: number | null;
                    rate_limit_rpm?: number | null;
                } = {
                    kind,
                    storage_limit_bytes: draft.storageUnlimited ? null : storage_mb,
                    entry_count_limit: draft.entriesUnlimited ? null : entries_val,
                    max_file_size_mb: cols.maxFile ? parseNullableNum(draft.maxFileMb) : undefined,
                    preferred_chunk_size_mb: cols.chunk ? parseNullableNum(draft.chunkMb) : undefined,
                    rate_limit_upload_rpm: cols.uploadRpm ? parseNullableNum(draft.uploadRpm) : undefined,
                    rate_limit_rpm: cols.rateRpm ? parseNullableNum(draft.rateRpm) : undefined,
                };
                if (kind === "organisation") {
                    body.name = t_row.name;
                } else {
                    body.id = t_row.id;
                }
                const result = await updateQuota(body);
                if (result.error || !result.data) {
                    throw new Error(result.error || "Quota update failed");
                }
                show_event("success", `Quota updated for ${result.data.label ?? key}`);
                setDrafts((t_d) => {
                    const next = { ...t_d };
                    delete next[key];
                    return next;
                });
                await load();
            } catch (error) {
                show_event("error", error instanceof Error ? error.message : "Quota update failed");
            } finally {
                setSavingKey(null);
            }
        },
        [kind, drafts, load, show_event],
    );

    const labelOf = (t_row: QuotaRow) => t_row.email ?? t_row.name ?? `#${t_row.id}`;

    return (
        <div className="query-builder">
            <div className="query-controls">
                <div className="query-controls-row">
                    <select className="input-desktop w-64" value={kind} onChange={(t_e) => setKind(t_e.target.value as QuotaKind)}>
                        <option value="user">USERS</option>
                        <option value="service">SERVICES</option>
                        <option value="organisation">ORGANISATIONS</option>
                        <option value="domain">DOMAINS</option>
                    </select>
                    <input
                        className="input-desktop flex-1"
                        placeholder={
                            kind === "organisation"
                                ? "SEARCH ORGANISATION"
                                : kind === "domain"
                                  ? "SEARCH DOMAIN / PATH / ORGANISATION"
                                  : "SEARCH EMAIL / NAME / ORGANISATION"
                        }
                        value={search}
                        onChange={(t_e) => setSearch(t_e.target.value)}
                        onKeyDown={(t_e) => {
                            if (t_e.key === "Enter") load();
                        }}
                    />
                    <button className="btn-desktop-primary w-12" onClick={load} disabled={loading}>
                        {loading ? <Loader2 className="animate-spin" size={18} /> : <Search size={18} />}
                    </button>
                </div>
            </div>

            {rows.length > 0 && (
                <div className="roster-card">
                    <div className="roster-title">
                        QUOTA & CONSTRAINT LEDGER — {kind.toUpperCase()} — {rows.length} ROW{rows.length === 1 ? "" : "S"}
                    </div>
                    <div className="datagrid-wrapper">
                        <table className="datagrid-industrial">
                            <thead>
                                <tr>
                                    <th>{KIND_LABEL[kind]}</th>
                                    <th>USED / STORAGE CAP (MB)</th>
                                    <th>ENTRIES / ENTRY CAP</th>
                                    {KIND_COLUMNS[kind].maxFile && <th>MAX FILE (MB)</th>}
                                    {KIND_COLUMNS[kind].chunk && <th>CHUNK (MB)</th>}
                                    {KIND_COLUMNS[kind].uploadRpm && <th>UPLOAD RPM</th>}
                                    {KIND_COLUMNS[kind].rateRpm && <th>API RPM</th>}
                                    <th className="text-right">OPERATIONS</th>
                                </tr>
                            </thead>
                            <tbody>
                                {rows.map((t_r) => {
                                    const key = draftKey(t_r, kind);
                                    const draft = draftFor(t_r);
                                    const cols = KIND_COLUMNS[kind];
                                    return (
                                        <tr key={key}>
                                            <td>
                                                <div className="admin-cell-bold">{labelOf(t_r)}</div>
                                                {kind === "domain" && t_r.path && (
                                                    <div className="admin-cell-muted font-mono">{t_r.path}</div>
                                                )}
                                                {kind !== "domain" && t_r.organisation && (
                                                    <div className="admin-cell-muted">{t_r.organisation}</div>
                                                )}
                                            </td>
                                            <td>
                                                <div className="query-controls-row">
                                                    <span className="text-xs text-muted-foreground mr-1">
                                                        {bytesToMb(t_r.storage_used_bytes)} /
                                                    </span>
                                                    <input
                                                        className="input-desktop w-28"
                                                        type="number"
                                                        min={0}
                                                        step="any"
                                                        placeholder="∞"
                                                        disabled={draft.storageUnlimited}
                                                        value={draft.storageUnlimited ? "" : draft.storageMb}
                                                        onChange={(t_e) => setDraft(t_r, { storageMb: t_e.target.value })}
                                                    />
                                                    <label className="admin-config-check">
                                                        <input
                                                            type="checkbox"
                                                            checked={draft.storageUnlimited}
                                                            onChange={(t_e) => setDraft(t_r, { storageUnlimited: t_e.target.checked })}
                                                        />
                                                        <span>∞</span>
                                                    </label>
                                                </div>
                                            </td>
                                            <td>
                                                <div className="query-controls-row">
                                                    <span className="text-xs text-muted-foreground mr-1">{t_r.entries_used} /</span>
                                                    <input
                                                        className="input-desktop w-24"
                                                        type="number"
                                                        min={0}
                                                        step={1}
                                                        placeholder="∞"
                                                        disabled={draft.entriesUnlimited}
                                                        value={draft.entriesUnlimited ? "" : draft.entries}
                                                        onChange={(t_e) => setDraft(t_r, { entries: t_e.target.value })}
                                                    />
                                                    <label className="admin-config-check">
                                                        <input
                                                            type="checkbox"
                                                            checked={draft.entriesUnlimited}
                                                            onChange={(t_e) => setDraft(t_r, { entriesUnlimited: t_e.target.checked })}
                                                        />
                                                        <span>∞</span>
                                                    </label>
                                                </div>
                                            </td>
                                            <td>
                                                {cols.maxFile && (
                                                    <input
                                                        className="input-desktop w-24"
                                                        type="number"
                                                        min={1}
                                                        placeholder="SYS"
                                                        value={draft.maxFileMb}
                                                        onChange={(t_e) => setDraft(t_r, { maxFileMb: t_e.target.value })}
                                                    />
                                                )}
                                            </td>
                                            <td>
                                                {cols.chunk && (
                                                    <input
                                                        className="input-desktop w-20"
                                                        type="number"
                                                        min={1}
                                                        placeholder="5"
                                                        value={draft.chunkMb}
                                                        onChange={(t_e) => setDraft(t_r, { chunkMb: t_e.target.value })}
                                                    />
                                                )}
                                            </td>
                                            <td>
                                                {cols.uploadRpm && (
                                                    <input
                                                        className="input-desktop w-24"
                                                        type="number"
                                                        min={1}
                                                        placeholder="10000"
                                                        value={draft.uploadRpm}
                                                        onChange={(t_e) => setDraft(t_r, { uploadRpm: t_e.target.value })}
                                                    />
                                                )}
                                            </td>
                                            <td>
                                                {cols.rateRpm && (
                                                    <input
                                                        className="input-desktop w-24"
                                                        type="number"
                                                        min={1}
                                                        placeholder="SYS"
                                                        value={draft.rateRpm}
                                                        onChange={(t_e) => setDraft(t_r, { rateRpm: t_e.target.value })}
                                                    />
                                                )}
                                            </td>
                                            <td>
                                                <div className="admin-actions-right">
                                                    <button
                                                        className="btn-desktop h-7 px-3"
                                                        onClick={() => handleSave(t_r)}
                                                        disabled={saving_key === key}
                                                    >
                                                        {saving_key === key ? (
                                                            <Loader2 className="animate-spin" size={14} />
                                                        ) : (
                                                            <Save size={14} />
                                                        )}
                                                    </button>
                                                </div>
                                            </td>
                                        </tr>
                                    );
                                })}
                            </tbody>
                        </table>
                    </div>
                </div>
            )}

            <div className="query-help">
                <strong>Granular Constraints</strong> allow setting custom Storage Quotas and Entry Caps per User, Service, Organisation or{" "}
                <strong>Domain</strong> (namespace caps cover the whole sub-tree). Users and Services additionally accept Maximum File Size
                (MB), Upload Chunk Size (MB), Upload Rate (RPM), and General API Rate (RPM). Empty fields seamlessly fall back to system
                defaults; the usage column reflects live consumption (domains count the full namespace sub-tree).
            </div>
        </div>
    );
}
