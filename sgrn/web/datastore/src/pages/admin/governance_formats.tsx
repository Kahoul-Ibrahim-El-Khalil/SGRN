import { useState, useCallback } from "react";
import { Loader2, Search, Plus, Trash2 } from "lucide-react";
import { useEvent } from "@/contexts/EventContext";
import { fetchFormats, upsertFormat, deleteFormat, type StorageFormat } from "@/backend/api/governance";

interface NewFormatForm {
    extension: string;
    mime_type: string;
    is_compressed: boolean;
    is_allowed: boolean;
    description: string;
}

const INITIAL_NEW_FORMAT: NewFormatForm = {
    extension: "",
    mime_type: "",
    is_compressed: true,
    is_allowed: true,
    description: "",
};

export function FormatsPanel() {
    const { showEvent: show_event } = useEvent();
    const [formats, setFormats] = useState<StorageFormat[]>([]);
    const [search, setSearch] = useState("");
    const [allowed_filter, setAllowedFilter] = useState("");
    const [loading, setLoading] = useState(false);
    const [saving, setSaving] = useState(false);
    const [arming_delete, setArmingDelete] = useState<string | null>(null);

    const [new_format, setNewFormat] = useState<NewFormatForm>(INITIAL_NEW_FORMAT);
    const patchNewFormat = useCallback((t_patch: Partial<NewFormatForm>) => setNewFormat((t_prev) => ({ ...t_prev, ...t_patch })), []);

    const load = useCallback(async () => {
        setLoading(true);
        try {
            const result = await fetchFormats(search, allowed_filter);
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to load formats");
            }
            setFormats(result.data.formats);
        } catch (error) {
            console.error("Failed to fetch formats:", error);
            show_event("error", "Unable to load formats registry");
        } finally {
            setLoading(false);
        }
    }, [search, allowed_filter, show_event]);

    const handleAdd = useCallback(async () => {
        if (!new_format.extension.trim() || !new_format.mime_type.trim()) {
            show_event("error", "Extension and MIME type are required");
            return;
        }
        setSaving(true);
        try {
            const result = await upsertFormat({
                extension: new_format.extension.trim().toLowerCase(),
                mime_type: new_format.mime_type.trim(),
                is_compressed: new_format.is_compressed,
                is_allowed: new_format.is_allowed,
                description: new_format.description.trim() || undefined,
            });
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to save format");
            }
            show_event(
                "success",
                result.data.created ? `Format ${result.data.extension} added` : `Format ${result.data.extension} updated`,
            );
            setNewFormat((t_prev) => ({ ...INITIAL_NEW_FORMAT, is_compressed: t_prev.is_compressed, is_allowed: t_prev.is_allowed }));
            await load();
        } catch (error) {
            console.error("Format save failed:", error);
            show_event("error", error instanceof Error ? error.message : "Format save failed");
        } finally {
            setSaving(false);
        }
    }, [new_format, load, show_event]);

    const handleToggleAllowed = useCallback(
        async (t_format: StorageFormat) => {
            try {
                const result = await upsertFormat({
                    extension: t_format.extension,
                    mime_type: t_format.mime_type,
                    is_compressed: t_format.is_compressed,
                    is_allowed: !t_format.is_allowed,
                });
                if (result.error) {
                    throw new Error(result.error);
                }
                show_event("success", `${t_format.extension} ${!t_format.is_allowed ? "allowed" : "blocked"}`);
                await load();
            } catch (error) {
                show_event("error", error instanceof Error ? error.message : "Toggle failed");
            }
        },
        [load, show_event],
    );

    const handleDelete = useCallback(
        async (t_ext: string) => {
            if (arming_delete !== t_ext) {
                setArmingDelete(t_ext);
                return;
            }
            setArmingDelete(null);
            try {
                const result = await deleteFormat(t_ext);
                if (result.error) {
                    throw new Error(result.error);
                }
                show_event("success", `Format ${t_ext} removed`);
                await load();
            } catch (error) {
                show_event("error", error instanceof Error ? error.message : "Delete failed");
            }
        },
        [arming_delete, load, show_event],
    );

    return (
        <div className="query-builder">
            <div className="query-controls">
                <div className="query-controls-row">
                    <input
                        className="input-desktop flex-1"
                        placeholder="SEARCH EXTENSION OR MIME"
                        value={search}
                        onChange={(t_e) => setSearch(t_e.target.value)}
                        onKeyDown={(t_e) => {
                            if (t_e.key === "Enter") load();
                        }}
                    />
                    <select className="input-desktop w-64" value={allowed_filter} onChange={(t_e) => setAllowedFilter(t_e.target.value)}>
                        <option value="">ALLOWED: ANY</option>
                        <option value="true">ALLOWED ONLY</option>
                        <option value="false">BLOCKED ONLY</option>
                    </select>
                    <button className="btn-desktop-primary w-12" onClick={load} disabled={loading}>
                        {loading ? <Loader2 className="animate-spin" size={18} /> : <Search size={18} />}
                    </button>
                </div>
            </div>

            {formats.length > 0 && (
                <div className="roster-card">
                    <div className="roster-title">
                        FORMATS REGISTRY — {formats.length} ENTR{formats.length === 1 ? "Y" : "IES"}
                    </div>
                    <div className="datagrid-wrapper">
                        <table className="datagrid-industrial">
                            <thead>
                                <tr>
                                    <th>EXTENSION</th>
                                    <th>MIME TYPE</th>
                                    <th>COMPRESSED</th>
                                    <th>UPLOADS</th>
                                    <th className="text-right">OPERATIONS</th>
                                </tr>
                            </thead>
                            <tbody>
                                {formats.map((t_f) => (
                                    <tr key={t_f.extension}>
                                        <td className="admin-cell-primary">{t_f.extension}</td>
                                        <td>{t_f.mime_type}</td>
                                        <td>{t_f.is_compressed ? "YES" : "NO"}</td>
                                        <td>
                                            {t_f.is_allowed ? (
                                                <span className="badge-status badge-status--active">ALLOWED</span>
                                            ) : (
                                                <span className="badge-status">BLOCKED</span>
                                            )}
                                        </td>
                                        <td>
                                            <div className="admin-actions-right">
                                                <button className="btn-desktop h-7 px-3" onClick={() => handleToggleAllowed(t_f)}>
                                                    {t_f.is_allowed ? "BLOCK" : "ALLOW"}
                                                </button>
                                                <button
                                                    className={`btn-desktop h-7 px-3 ${arming_delete === t_f.extension ? "btn-desktop-primary" : ""}`}
                                                    onClick={() => handleDelete(t_f.extension)}
                                                >
                                                    {arming_delete === t_f.extension ? "CONFIRM" : <Trash2 size={14} />}
                                                </button>
                                            </div>
                                        </td>
                                    </tr>
                                ))}
                            </tbody>
                        </table>
                    </div>
                </div>
            )}

            <div className="roster-card">
                <div className="roster-title">ADD / CURATE FORMAT</div>
                <div className="query-controls-row">
                    <input
                        className="input-desktop w-64"
                        placeholder="EXTENSION (e.g. parquet)"
                        value={new_format.extension}
                        onChange={(t_e) => patchNewFormat({ extension: t_e.target.value })}
                        maxLength={15}
                    />
                    <input
                        className="input-desktop flex-1"
                        placeholder="MIME TYPE (e.g. application/vnd.apache.parquet)"
                        value={new_format.mime_type}
                        onChange={(t_e) => patchNewFormat({ mime_type: t_e.target.value })}
                        maxLength={128}
                    />
                    <label className="admin-config-check">
                        <input
                            type="checkbox"
                            checked={new_format.is_compressed}
                            onChange={(t_e) => patchNewFormat({ is_compressed: t_e.target.checked })}
                        />
                        <span>COMPRESSED</span>
                    </label>
                    <label className="admin-config-check">
                        <input
                            type="checkbox"
                            checked={new_format.is_allowed}
                            onChange={(t_e) => patchNewFormat({ is_allowed: t_e.target.checked })}
                        />
                        <span>ALLOWED</span>
                    </label>
                    <button className="btn-desktop-primary" onClick={handleAdd} disabled={saving}>
                        {saving ? <Loader2 className="animate-spin" size={18} /> : <Plus size={18} />}
                        <span>&nbsp;SAVE</span>
                    </button>
                </div>
                <div className="query-controls-row">
                    <input
                        className="input-desktop flex-1"
                        placeholder="DESCRIPTION (optional)"
                        value={new_format.description}
                        onChange={(t_e) => patchNewFormat({ description: t_e.target.value })}
                    />
                </div>
            </div>

            <div className="query-help">
                <strong>Blocked</strong> formats reject new uploads at the service layer; history stays readable. <strong>Delete</strong> is
                refused while files still reference the extension — block first, purge history through garbage collection, then delete.
                Files whose extension is not listed here are stored with a null format — the suffix stays part of the file name. Add an
                entry to recognize it.
            </div>
        </div>
    );
}
