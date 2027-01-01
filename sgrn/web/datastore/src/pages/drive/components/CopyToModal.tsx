import React, { useState, useEffect } from "react";
import { Copy, Loader2, Check } from "lucide-react";
import { authenticatedFetch, readBody } from "@/backend/api/fetcher";

interface CopyToModalProps {
    isOpen: boolean;
    itemCount: number;
    defaultName?: string;
    onClose: () => void;
    onConfirm: (opts: { targetDomain?: string; newName?: string }) => Promise<void>;
}

export const CopyToModal: React.FC<CopyToModalProps> = ({
    isOpen: t_is_open,
    itemCount: t_item_count,
    defaultName: t_default_name,
    onClose: t_on_close,
    onConfirm: t_on_confirm,
}) => {
    const [target_type, setTargetType] = useState<"personal" | "domain">("personal");
    const [target_domain, setTargetDomain] = useState("");
    const [new_name, setNewName] = useState(t_default_name || "");
    const [domains, setDomains] = useState<string[]>([]);
    const [loading, setLoading] = useState(false);

    useEffect(() => {
        if (!t_is_open) return;
        setNewName(t_default_name || "");
        authenticatedFetch("/api/v1/domains")
            .then((t_r) => (t_r.ok ? readBody<Array<{ name?: string }>>(t_r) : []))
            .then((t_rows) => {
                if (Array.isArray(t_rows)) {
                    const names = t_rows.map((t_d) => String(t_d.name || "")).filter(Boolean);
                    setDomains(names);
                    if (names.length > 0 && !target_domain) setTargetDomain(names[0]);
                }
            })
            .catch(() => {});
    }, [t_is_open, t_default_name, target_domain]);

    if (!t_is_open) return null;

    const handleSubmit = async () => {
        if (loading) return;
        if (target_type === "domain" && !target_domain.trim()) return;
        setLoading(true);
        try {
            await t_on_confirm({
                targetDomain: target_type === "domain" ? target_domain.trim() : undefined,
                newName: t_item_count === 1 && new_name.trim() ? new_name.trim() : undefined,
            });
            t_on_close();
        } finally {
            setLoading(false);
        }
    };

    return (
        <div className="rename-modal-overlay" onClick={t_on_close}>
            <div className="rename-modal" onClick={(t_e) => t_e.stopPropagation()}>
                <div className="rename-modal-header">
                    <div className="rename-modal-icon">
                        <Copy size={20} />
                    </div>
                    <h2 className="rename-modal-title">
                        Copy {t_item_count} item{t_item_count === 1 ? "" : "s"} to…
                    </h2>
                </div>

                <div className="flex flex-col gap-3">
                    <select
                        className="rename-modal-input"
                        value={target_type}
                        onChange={(t_e) => setTargetType(t_e.target.value as "personal" | "domain")}
                    >
                        <option value="personal">Personal Root</option>
                        <option value="domain">Domain Namespace</option>
                    </select>

                    {target_type === "domain" && (
                        <select className="rename-modal-input" value={target_domain} onChange={(t_e) => setTargetDomain(t_e.target.value)}>
                            {domains.length === 0 ? (
                                <option value="">No domains available</option>
                            ) : (
                                domains.map((t_d) => (
                                    <option key={t_d} value={t_d}>
                                        @{t_d}
                                    </option>
                                ))
                            )}
                        </select>
                    )}

                    {t_item_count === 1 && (
                        <input
                            type="text"
                            value={new_name}
                            onChange={(t_e) => setNewName(t_e.target.value)}
                            className="rename-modal-input"
                            placeholder="Optional new name"
                        />
                    )}
                </div>

                <div className="rename-modal-actions">
                    <button type="button" onClick={t_on_close} disabled={loading} className="rename-modal-btn">
                        Cancel
                    </button>
                    <button
                        type="button"
                        onClick={handleSubmit}
                        disabled={loading || (target_type === "domain" && !target_domain)}
                        className="rename-modal-btn rename-modal-btn-primary"
                    >
                        {loading ? <Loader2 size={14} className="animate-spin" /> : <Check size={14} />}
                        <span>&nbsp;Copy</span>
                    </button>
                </div>
            </div>
        </div>
    );
};
