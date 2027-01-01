import React from "react";

interface HighlightProps {
    text: string;
    query: string;
}

/**
 * Highlights the occurrences of a query string within a text.
 *
 * Uses a theme-aware CSS class instead of hard-coded colours so it stays
 * readable in both light and dark themes.
 */
export const Highlight = React.memo(function Highlight({ text: t_text, query: t_query }: HighlightProps) {
    if (!t_query.trim()) {
        return <>{t_text}</>;
    }

    // Escape regex special characters
    const escaped_query = t_query.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
    const parts = t_text.split(new RegExp(`(${escaped_query})`, "gi"));
    const lower_query = t_query.toLowerCase();

    return (
        <>
            {parts.map((t_part, t_i) =>
                t_part.toLowerCase() === lower_query ? (
                    <mark key={t_i} className="drive-highlight">
                        {t_part}
                    </mark>
                ) : (
                    t_part
                ),
            )}
        </>
    );
});
