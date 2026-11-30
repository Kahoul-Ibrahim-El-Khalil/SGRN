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
    const { showEvent } = useEvent();
    const [formats, setFormats] = useState<StorageFormat[]>([]);
    const [search, setSearch] = useState("");
    const [allowedFilter, setAllowedFilter] = useState("");
    const [loading, setLoading] = useState(false);
    const [saving, setSaving] = useState(false);
    const [armingDelete, setArmingDelete] = useState<string | null>(null);

    const [newFormat, setNewFormat] = useState<NewFormatForm>(INITIAL_NEW_FORMAT);
    const patchNewFormat = useCallback((t_patch: Partial<NewFormatForm>) => setNewFormat((prev) => ({ ...prev, ...t_patch })), []);

    const load = useCallback(async () => {
        setLoading(true);
        try {
            const result = await fetchFormats(search, allowedFilter);
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to load formats");
            }
            setFormats(result.data.formats);
        } catch (error) {
            console.error("Failed to fetch formats:", error);
            showEvent("error", "Unable to load formats registry");
        } finally {
            setLoading(false);
        }
    }, [search, allowedFilter, showEvent]);

    const handleAdd = useCallback(async () => {
        if (!newFormat.extension.trim() || !newFormat.mime_type.trim()) {
            showEvent("error", "Extension and MIME type are required");
            return;
        }
        setSaving(true);
        try {
            const result = await upsertFormat({
                extension: newFormat.extension.trim().toLowerCase(),
                mime_type: newFormat.mime_type.trim(),
                is_compressed: newFormat.is_compressed,
                is_allowed: newFormat.is_allowed,
                description: newFormat.description.trim() || undefined,
            });
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to save format");
            }
            showEvent("success", result.data.created ? `Format ${result.data.extension} added` : `Format ${result.data.extension} updated`);
            setNewFormat((prev) => ({ ...INITIAL_NEW_FORMAT, is_compressed: prev.is_compressed, is_allowed: prev.is_allowed }));
            await load();
        } catch (error) {
            console.error("Format save failed:", error);
            showEvent("error", error instanceof Error ? error.message : "Format save failed");
        } finally {
            setSaving(false);
        }
    }, [newFormat, load, showEvent]);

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
                showEvent("success", `${t_format.extension} ${!t_format.is_allowed ? "allowed" : "blocked"}`);
                await load();
            } catch (error) {
                showEvent("error", error instanceof Error ? error.message : "Toggle failed");
            }
        },
        [load, showEvent],
    );

    const handleDelete = useCallback(
        async (t_ext: string) => {
            if (armingDelete !== t_ext) {
                setArmingDelete(t_ext);
                return;
            }
            setArmingDelete(null);
            try {
                const result = await deleteFormat(t_ext);
                if (result.error) {
                    throw new Error(result.error);
                }
                showEvent("success", `Format ${t_ext} removed`);
                await load();
            } catch (error) {
                showEvent("error", error instanceof Error ? error.message : "Delete failed");
            }
        },
        [armingDelete, load, showEvent],
    );

    return (
        <div className="query-builder">
            <div className="query-controls">
                <div className="query-controls-row">
                    <input
                        className="input-desktop flex-1"
                        placeholder="SEARCH EXTENSION OR MIME"
                        value={search}
                        onChange={(e) => setSearch(e.target.value)}
                        onKeyDown={(e) => {
                            if (e.key === "Enter") load();
                        }}
                    />
                    <select className="input-desktop w-64" value={allowedFilter} onChange={(e) => setAllowedFilter(e.target.value)}>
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
                                {formats.map((f) => (
                                    <tr key={f.extension}>
                                        <td className="admin-cell-primary">{f.extension}</td>
                                        <td>{f.mime_type}</td>
                                        <td>{f.is_compressed ? "YES" : "NO"}</td>
                                        <td>
                                            {f.is_allowed ? (
                                                <span className="badge-status badge-status--active">ALLOWED</span>
                                            ) : (
                                                <span className="badge-status">BLOCKED</span>
                                            )}
                                        </td>
                                        <td>
                                            <div className="admin-actions-right">
                                                <button className="btn-desktop h-7 px-3" onClick={() => handleToggleAllowed(f)}>
                                                    {f.is_allowed ? "BLOCK" : "ALLOW"}
                                                </button>
                                                <button
                                                    className={`btn-desktop h-7 px-3 ${armingDelete === f.extension ? "btn-desktop-primary" : ""}`}
                                                    onClick={() => handleDelete(f.extension)}
                                                >
                                                    {armingDelete === f.extension ? "CONFIRM" : <Trash2 size={14} />}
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
                        value={newFormat.extension}
                        onChange={(e) => patchNewFormat({ extension: e.target.value })}
                        maxLength={15}
                    />
                    <input
                        className="input-desktop flex-1"
                        placeholder="MIME TYPE (e.g. application/vnd.apache.parquet)"
                        value={newFormat.mime_type}
                        onChange={(e) => patchNewFormat({ mime_type: e.target.value })}
                        maxLength={128}
                    />
                    <label className="admin-config-check">
                        <input
                            type="checkbox"
                            checked={newFormat.is_compressed}
                            onChange={(e) => patchNewFormat({ is_compressed: e.target.checked })}
                        />
                        <span>COMPRESSED</span>
                    </label>
                    <label className="admin-config-check">
                        <input
                            type="checkbox"
                            checked={newFormat.is_allowed}
                            onChange={(e) => patchNewFormat({ is_allowed: e.target.checked })}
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
                        value={newFormat.description}
                        onChange={(e) => patchNewFormat({ description: e.target.value })}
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
