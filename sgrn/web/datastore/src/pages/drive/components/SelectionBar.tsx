import React from "react";
import { X, Trash2, Move, Copy, CheckSquare } from "lucide-react";

interface SelectionBarProps {
    selectedCount: number;
    onClear: () => void;
    onDelete: () => void;
    onMove: () => void;
    onCopy: () => void;
}

export const SelectionBar: React.FC<SelectionBarProps> = ({
    selectedCount: t_selected_count,
    onClear: t_on_clear,
    onDelete: t_on_delete,
    onMove: t_on_move,
    onCopy: t_on_copy,
}) => {
    if (t_selected_count === 0) return null;

    return (
        <div className="drive-selection-bar">
            <div className="flex items-center gap-4 pr-6 border-r border-border/30">
                <CheckSquare size={18} className="text-primary" />
                <span className="text-[11px] font-black uppercase tracking-widest">{t_selected_count} SELECTED</span>
            </div>

            <div className="flex gap-2">
                <button onClick={t_on_copy} className="btn-industrial-secondary gap-2 h-9 px-4 hover:text-primary transition-colors">
                    <Copy size={14} /> COPY TO
                </button>
                <button onClick={t_on_move} className="btn-industrial-secondary gap-2 h-9 px-4 hover:text-primary transition-colors">
                    <Move size={14} /> MOVE
                </button>
                <button
                    onClick={t_on_delete}
                    className="btn-industrial-secondary gap-2 h-9 px-4 border-destructive/20 text-destructive hover:bg-destructive/10"
                >
                    <Trash2 size={14} /> DELETE
                </button>
            </div>

            <button
                onClick={t_on_clear}
                className="p-1 text-muted-foreground/40 hover:text-foreground transition-colors ml-2"
                title="Clear selection"
            >
                <X size={20} />
            </button>
        </div>
    );
};
