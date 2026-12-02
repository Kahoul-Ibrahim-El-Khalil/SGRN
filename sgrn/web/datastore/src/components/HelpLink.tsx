import { HelpCircle } from "lucide-react";
import { CONTEXTUAL_HELP_TARGETS, type ContextualHelpKey } from "@/docs/docsCatalog";
import { useHelp } from "@/contexts/HelpContext";

interface HelpLinkProps {
    topic: ContextualHelpKey;
    label?: string;
    compact?: boolean;
    className?: string;
}

export function HelpLink({ topic, label, compact = true, className = "" }: HelpLinkProps) {
    const { openHelpTopic } = useHelp();
    const target = CONTEXTUAL_HELP_TARGETS[topic];

    return (
        <button
            type="button"
            onClick={() => openHelpTopic(topic)}
            title={target.label}
            aria-label={target.label}
            className={`docs-help-trigger ${compact ? "docs-help-trigger-compact" : ""} ${className}`.trim()}
        >
            <HelpCircle size={14} className="shrink-0" />
            {label ? <span>{label}</span> : null}
        </button>
    );
}
