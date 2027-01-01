import { useEffect, useMemo, useState } from "react";
import { useLocation, useNavigate, useParams } from "react-router-dom";
import { ArrowLeft, ArrowRight, BookOpen, ChevronRight, Menu, Search, X } from "lucide-react";
import { PageLayout } from "@/components/PageLayout";
import { MarkdownRenderer } from "@/components/MarkdownRenderer";
import { getAdjacentArticles, getAllArticles, getArticleById, getSectionMeta, getSections, searchArticles } from "@/docs/docsCatalog";

export default function DocsPage() {
    const params = useParams();
    const location = useLocation();
    const navigate = useNavigate();
    const [search_query, setSearchQuery] = useState("");
    const [mobile_nav_open, setMobileNavOpen] = useState(false);

    const requested_id = params["*"] || "overview";
    const article = getArticleById(requested_id);
    const sections = getSections();
    const all_articles = getAllArticles();

    const search_results = useMemo(() => searchArticles(search_query), [search_query]);
    const is_searching = search_query.trim().length > 0;

    const articles_by_section = useMemo(() => {
        const grouped = new Map<string, (typeof all_articles)[number][]>();
        for (const section of sections) {
            grouped.set(section.id, []);
        }
        for (const item of all_articles) {
            const list = grouped.get(item.meta.section);
            if (list) list.push(item);
        }
        return grouped;
    }, [sections, all_articles]);

    useEffect(() => {
        if (!location.hash) {
            window.scrollTo({ top: 0 });
            return;
        }
        const target_id = location.hash.slice(1);
        const el = document.getElementById(target_id);
        if (el) {
            el.scrollIntoView({ behavior: "smooth", block: "start" });
        }
    }, [article?.id, location.hash]);

    const openArticle = (t_id: string, t_hash?: string) => {
        setMobileNavOpen(false);
        navigate(`/docs/${t_id}${t_hash ? `#${t_hash}` : ""}`);
    };

    if (!article) {
        return (
            <PageLayout title="Help Center">
                <div className="docs-main-card">
                    <h2 className="text-lg font-bold mb-2">Documentation article not found</h2>
                    <p className="text-sm text-muted-foreground mb-4">
                        No article matches <code>{requested_id}</code>.
                    </p>
                    <button type="button" onClick={() => openArticle("overview")} className="btn-desktop-primary">
                        Return to Documentation Overview
                    </button>
                </div>
            </PageLayout>
        );
    }

    const section_meta = getSectionMeta(article.meta.section);
    const { prev, next } = getAdjacentArticles(article.id);

    return (
        <PageLayout title="Documentation & Help Center">
            <button type="button" onClick={() => setMobileNavOpen((t_v) => !t_v)} className="docs-help-trigger docs-mobile-toggle">
                <Menu size={14} />
                <span>{mobile_nav_open ? "Hide Navigation" : "Browse Documentation"}</span>
            </button>

            <div className="docs-shell">
                <aside className={`docs-sidebar ${mobile_nav_open ? "open" : ""}`} aria-label="Documentation navigation">
                    <div className="docs-search-box">
                        <Search size={14} className="docs-search-icon" />
                        <input
                            type="search"
                            value={search_query}
                            onChange={(t_e) => setSearchQuery(t_e.target.value)}
                            placeholder="Search docs, endpoints, CLI..."
                            className="docs-search-input"
                            aria-label="Search documentation"
                        />
                        {is_searching ? (
                            <button
                                type="button"
                                onClick={() => setSearchQuery("")}
                                className="docs-search-clear"
                                aria-label="Clear search"
                            >
                                <X size={13} />
                            </button>
                        ) : null}
                    </div>

                    {is_searching ? (
                        <div>
                            <div className="docs-nav-section-title">Search Results ({search_results.length})</div>
                            {search_results.length === 0 ? (
                                <p className="text-xs text-muted-foreground px-2 py-2">No matching articles found.</p>
                            ) : (
                                <ul className="docs-nav-list">
                                    {search_results.map(({ article: t_hit, snippet: t_snippet }) => (
                                        <li key={t_hit.id}>
                                            <button
                                                type="button"
                                                onClick={() => openArticle(t_hit.id)}
                                                className={`docs-nav-link ${t_hit.id === article.id ? "active" : ""}`}
                                            >
                                                <div className="font-semibold text-xs">{t_hit.meta.title}</div>
                                                <div className="text-[11px] text-muted-foreground line-clamp-2 mt-0.5">{t_snippet}</div>
                                            </button>
                                        </li>
                                    ))}
                                </ul>
                            )}
                        </div>
                    ) : (
                        sections.map((t_section) => {
                            const items = articles_by_section.get(t_section.id) ?? [];
                            if (items.length === 0) return null;
                            return (
                                <div key={t_section.id} className="docs-nav-section">
                                    <div className="docs-nav-section-title">{t_section.title}</div>
                                    <ul className="docs-nav-list">
                                        {items.map((t_item) => (
                                            <li key={t_item.id}>
                                                <button
                                                    type="button"
                                                    onClick={() => openArticle(t_item.id)}
                                                    className={`docs-nav-link ${t_item.id === article.id ? "active" : ""}`}
                                                >
                                                    {t_item.meta.title}
                                                </button>
                                            </li>
                                        ))}
                                    </ul>
                                </div>
                            );
                        })
                    )}
                </aside>

                <article className="docs-main-card">
                    <nav className="docs-breadcrumb" aria-label="Breadcrumb">
                        <button type="button" onClick={() => openArticle("overview")}>
                            Help Center
                        </button>
                        <ChevronRight size={12} />
                        <span>{section_meta?.title ?? article.meta.section}</span>
                        <ChevronRight size={12} />
                        <span className="text-foreground font-medium">{article.meta.title}</span>
                    </nav>

                    <header className="docs-article-header">
                        <div className="docs-article-title-row">
                            <h1 className="docs-article-title">{article.meta.title}</h1>
                            {article.meta.related_route ? (
                                <button type="button" onClick={() => navigate(article.meta.related_route!)} className="docs-help-trigger">
                                    <BookOpen size={13} />
                                    <span>Open in Dashboard</span>
                                </button>
                            ) : null}
                        </div>
                        <p className="docs-article-desc">{article.meta.description}</p>
                        <div className="docs-meta-badges">
                            {article.meta.audience.map((t_aud) => (
                                <span key={t_aud} className="docs-badge docs-badge-audience">
                                    {t_aud}
                                </span>
                            ))}
                            {article.meta.tags.map((t_tag) => (
                                <span key={t_tag} className="docs-badge">
                                    #{t_tag}
                                </span>
                            ))}
                        </div>
                    </header>

                    <MarkdownRenderer content={article.content} sourcePath={article.sourcePath} />

                    <footer className="docs-pager">
                        {prev ? (
                            <button type="button" onClick={() => openArticle(prev.id)} className="docs-pager-btn">
                                <span className="docs-pager-dir flex items-center gap-1">
                                    <ArrowLeft size={11} /> Previous
                                </span>
                                <span className="docs-pager-title">{prev.meta.title}</span>
                            </button>
                        ) : (
                            <div />
                        )}
                        {next ? (
                            <button type="button" onClick={() => openArticle(next.id)} className="docs-pager-btn next">
                                <span className="docs-pager-dir flex items-center gap-1">
                                    Next <ArrowRight size={11} />
                                </span>
                                <span className="docs-pager-title">{next.meta.title}</span>
                            </button>
                        ) : (
                            <div />
                        )}
                    </footer>
                </article>

                {article.headings.length > 0 ? (
                    <aside className="docs-toc" aria-label="Table of contents">
                        <div className="docs-toc-title">On this page</div>
                        {article.headings.map((t_h) => (
                            <a key={t_h.id} href={`#${t_h.id}`} className={`docs-toc-link docs-toc-level-${t_h.level}`}>
                                {t_h.text}
                            </a>
                        ))}
                    </aside>
                ) : null}
            </div>
        </PageLayout>
    );
}
