import { HelpCircle } from "lucide-react";
import { CONTEXTUAL_HELP_TARGETS, type ContextualHelpKey } from "@/docs/docsCatalog";
import { useHelp } from "@/contexts/HelpContext";

interface HelpLinkProps {
    topic: ContextualHelpKey;
    label?: string;
    compact?: boolean;
    className?: string;
}

export function HelpLink({ topic: t_topic, label: t_label, compact: t_compact = true, className: t_class_name = "" }: HelpLinkProps) {
    const { openHelpTopic: open_help_topic } = useHelp();
    const target = CONTEXTUAL_HELP_TARGETS[t_topic];

    return (
        <button
            type="button"
            onClick={() => open_help_topic(t_topic)}
            title={target.label}
            aria-label={target.label}
            className={`docs-help-trigger ${t_compact ? "docs-help-trigger-compact" : ""} ${t_class_name}`.trim()}
        >
            <HelpCircle size={14} className="shrink-0" />
            {t_label ? <span>{t_label}</span> : null}
        </button>
    );
}
