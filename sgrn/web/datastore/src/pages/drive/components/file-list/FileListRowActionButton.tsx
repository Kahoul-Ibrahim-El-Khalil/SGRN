import type { LucideIcon } from "lucide-react";

interface FileListRowActionButtonProps {
    icon: LucideIcon;
    label: string;
    onClick: () => void;
    danger?: boolean;
}

export function FileListRowActionButton({
    icon: Icon,
    label: t_label,
    onClick: t_on_click,
    danger: t_danger = false,
}: FileListRowActionButtonProps) {
    return (
        <button
            type="button"
            className={`drive-row-btn${t_danger ? " drive-row-btn--danger" : ""}`}
            title={t_label}
            aria-label={t_label}
            onClick={(t_event) => {
                t_event.stopPropagation();
                t_on_click();
            }}
        >
            <Icon size={12} />
        </button>
    );
}
