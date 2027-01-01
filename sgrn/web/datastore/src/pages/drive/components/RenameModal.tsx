import React, { useState, useEffect, useRef } from "react";
import { Check, Loader2, Edit3 } from "lucide-react";

interface RenameModalProps {
    isOpen: boolean;
    initialName: string;
    onClose: () => void;
    onConfirm: (newName: string) => Promise<boolean>;
}

export const RenameModal: React.FC<RenameModalProps> = ({
    isOpen: t_is_open,
    initialName: t_initial_name,
    onClose: t_on_close,
    onConfirm: t_on_confirm,
}) => {
    const [new_name, setNewName] = useState(t_initial_name);
    const [loading, setLoading] = useState(false);
    const input_ref = useRef<HTMLInputElement>(null);

    useEffect(() => {
        if (t_is_open) {
            setNewName(t_initial_name);
            setTimeout(() => {
                input_ref.current?.focus();
                input_ref.current?.select();
            }, 100);
        }
    }, [t_is_open, t_initial_name]);

    if (!t_is_open) return null;

    const handleConfirm = async () => {
        if (loading) return;
        if (!new_name.trim() || new_name === t_initial_name) {
            t_on_close();
            return;
        }
        setLoading(true);
        try {
            const success = await t_on_confirm(new_name.trim());
            if (success) t_on_close();
        } finally {
            setLoading(false);
        }
    };

    return (
        <div className="rename-modal-overlay" onClick={t_on_close}>
            <div className="rename-modal" onClick={(t_e) => t_e.stopPropagation()}>
                <div className="rename-modal-header">
                    <div className="rename-modal-icon">
                        <Edit3 size={20} />
                    </div>
                    <h2 className="rename-modal-title">Rename</h2>
                </div>

                <input
                    ref={input_ref}
                    type="text"
                    value={new_name}
                    onChange={(t_e) => setNewName(t_e.target.value)}
                    onKeyDown={(t_e) => {
                        if (t_e.key === "Enter") handleConfirm();
                        if (t_e.key === "Escape") t_on_close();
                    }}
                    className="rename-modal-input"
                    placeholder="Enter new name..."
                />

                <div className="rename-modal-actions">
                    <button type="button" onClick={t_on_close} disabled={loading} className="rename-modal-btn">
                        Cancel
                    </button>
                    <button
                        type="button"
                        onClick={handleConfirm}
                        disabled={loading || !new_name.trim() || new_name === t_initial_name}
                        className="rename-modal-btn rename-modal-btn--primary"
                    >
                        {loading ? <Loader2 size={18} className="drive-spin" /> : <Check size={18} />}
                        Save Changes
                    </button>
                </div>
            </div>
        </div>
    );
};
