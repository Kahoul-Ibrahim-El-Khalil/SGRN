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

export const CopyToModal: React.FC<CopyToModalProps> = ({ isOpen, itemCount, defaultName, onClose, onConfirm }) => {
    const [targetType, setTargetType] = useState<"personal" | "domain">("personal");
    const [targetDomain, setTargetDomain] = useState("");
    const [newName, setNewName] = useState(defaultName || "");
    const [domains, setDomains] = useState<string[]>([]);
    const [loading, setLoading] = useState(false);

    useEffect(() => {
        if (!isOpen) return;
        setNewName(defaultName || "");
        authenticatedFetch("/api/v1/domains")
            .then((r) => (r.ok ? readBody<Array<{ name?: string }>>(r) : []))
            .then((rows) => {
                if (Array.isArray(rows)) {
                    const names = rows.map((d) => String(d.name || "")).filter(Boolean);
                    setDomains(names);
                    if (names.length > 0 && !targetDomain) setTargetDomain(names[0]);
                }
            })
            .catch(() => {});
    }, [isOpen, defaultName, targetDomain]);

    if (!isOpen) return null;

    const handleSubmit = async () => {
        if (loading) return;
        if (targetType === "domain" && !targetDomain.trim()) return;
        setLoading(true);
        try {
            await onConfirm({
                targetDomain: targetType === "domain" ? targetDomain.trim() : undefined,
                newName: itemCount === 1 && newName.trim() ? newName.trim() : undefined,
            });
            onClose();
        } finally {
            setLoading(false);
        }
    };

    return (
        <div className="rename-modal-overlay" onClick={onClose}>
            <div className="rename-modal" onClick={(e) => e.stopPropagation()}>
                <div className="rename-modal-header">
                    <div className="rename-modal-icon">
                        <Copy size={20} />
                    </div>
                    <h2 className="rename-modal-title">
                        Copy {itemCount} item{itemCount === 1 ? "" : "s"} to…
                    </h2>
                </div>

                <div className="flex flex-col gap-3">
                    <select
                        className="rename-modal-input"
                        value={targetType}
                        onChange={(e) => setTargetType(e.target.value as "personal" | "domain")}
                    >
                        <option value="personal">Personal Root</option>
                        <option value="domain">Domain Namespace</option>
                    </select>

                    {targetType === "domain" && (
                        <select className="rename-modal-input" value={targetDomain} onChange={(e) => setTargetDomain(e.target.value)}>
                            {domains.length === 0 ? (
                                <option value="">No domains available</option>
                            ) : (
                                domains.map((d) => (
                                    <option key={d} value={d}>
                                        @{d}
                                    </option>
                                ))
                            )}
                        </select>
                    )}

                    {itemCount === 1 && (
                        <input
                            type="text"
                            value={newName}
                            onChange={(e) => setNewName(e.target.value)}
                            className="rename-modal-input"
                            placeholder="Optional new name"
                        />
                    )}
                </div>

                <div className="rename-modal-actions">
                    <button type="button" onClick={onClose} disabled={loading} className="rename-modal-btn">
                        Cancel
                    </button>
                    <button
                        type="button"
                        onClick={handleSubmit}
                        disabled={loading || (targetType === "domain" && !targetDomain)}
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
