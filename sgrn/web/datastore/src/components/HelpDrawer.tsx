import { useEffect } from "react";
import { useNavigate } from "react-router-dom";
import { BookOpen, ExternalLink, X } from "lucide-react";
import { useHelp } from "@/contexts/HelpContext";
import { getArticleById } from "@/docs/docsCatalog";
import { MarkdownRenderer } from "@/components/MarkdownRenderer";

export function HelpDrawer() {
    const navigate = useNavigate();
    const { drawer, openHelp: open_help, closeHelp: close_help } = useHelp();

    useEffect(() => {
        if (!drawer.isOpen) return;
        const onKeyDown = (t_e: KeyboardEvent) => {
            if (t_e.key === "Escape") {
                close_help();
            }
        };
        window.addEventListener("keydown", onKeyDown);
        return () => window.removeEventListener("keydown", onKeyDown);
    }, [drawer.isOpen, close_help]);

    if (!drawer.isOpen || !drawer.articleId) {
        return null;
    }

    const article = getArticleById(drawer.articleId);
    if (!article) {
        return null;
    }

    const handleOpenFull = () => {
        const target = `/docs/${article.id}${drawer.hash ? `#${drawer.hash}` : ""}`;
        close_help();
        navigate(target);
    };

    return (
        <div className="docs-drawer-backdrop" onClick={close_help} role="dialog" aria-modal="true" aria-label={article.meta.title}>
            <aside className="docs-drawer-panel" onClick={(t_e) => t_e.stopPropagation()}>
                <div className="docs-drawer-header">
                    <div className="flex items-center gap-2 min-w-0">
                        <BookOpen size={16} className="shrink-0 text-primary" />
                        <span className="font-semibold text-sm truncate">{article.meta.title}</span>
                    </div>
                    <div className="flex items-center gap-2 shrink-0">
                        <button type="button" onClick={handleOpenFull} className="docs-help-trigger" title="Open in Help Center">
                            <span>Open in Help Center</span>
                            <ExternalLink size={12} />
                        </button>
                        <button type="button" onClick={close_help} className="docs-help-trigger" aria-label="Close help drawer">
                            <X size={14} />
                        </button>
                    </div>
                </div>
                <div className="docs-drawer-body">
                    <p className="text-xs text-muted-foreground mb-4">{article.meta.description}</p>
                    <MarkdownRenderer
                        content={article.content}
                        sourcePath={article.sourcePath}
                        onNavigateInternal={(t_target_id, t_hash) => open_help(t_target_id, t_hash)}
                    />
                </div>
            </aside>
        </div>
    );
}
