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
    const [searchQuery, setSearchQuery] = useState("");
    const [mobileNavOpen, setMobileNavOpen] = useState(false);

    const requestedId = params["*"] || "overview";
    const article = getArticleById(requestedId);
    const sections = getSections();
    const allArticles = getAllArticles();

    const searchResults = useMemo(() => searchArticles(searchQuery), [searchQuery]);
    const isSearching = searchQuery.trim().length > 0;

    const articlesBySection = useMemo(() => {
        const grouped = new Map<string, (typeof allArticles)[number][]>();
        for (const section of sections) {
            grouped.set(section.id, []);
        }
        for (const item of allArticles) {
            const list = grouped.get(item.meta.section);
            if (list) list.push(item);
        }
        return grouped;
    }, [sections, allArticles]);

    useEffect(() => {
        if (!location.hash) {
            window.scrollTo({ top: 0 });
            return;
        }
        const targetId = location.hash.slice(1);
        const el = document.getElementById(targetId);
        if (el) {
            el.scrollIntoView({ behavior: "smooth", block: "start" });
        }
    }, [article?.id, location.hash]);

    const openArticle = (id: string, hash?: string) => {
        setMobileNavOpen(false);
        navigate(`/docs/${id}${hash ? `#${hash}` : ""}`);
    };

    if (!article) {
        return (
            <PageLayout title="Help Center">
                <div className="docs-main-card">
                    <h2 className="text-lg font-bold mb-2">Documentation article not found</h2>
                    <p className="text-sm text-muted-foreground mb-4">
                        No article matches <code>{requestedId}</code>.
                    </p>
                    <button type="button" onClick={() => openArticle("overview")} className="btn-desktop-primary">
                        Return to Documentation Overview
                    </button>
                </div>
            </PageLayout>
        );
    }

    const sectionMeta = getSectionMeta(article.meta.section);
    const { prev, next } = getAdjacentArticles(article.id);

    return (
        <PageLayout title="Documentation & Help Center">
            <button type="button" onClick={() => setMobileNavOpen((v) => !v)} className="docs-help-trigger docs-mobile-toggle">
                <Menu size={14} />
                <span>{mobileNavOpen ? "Hide Navigation" : "Browse Documentation"}</span>
            </button>

            <div className="docs-shell">
                <aside className={`docs-sidebar ${mobileNavOpen ? "open" : ""}`} aria-label="Documentation navigation">
                    <div className="docs-search-box">
                        <Search size={14} className="docs-search-icon" />
                        <input
                            type="search"
                            value={searchQuery}
                            onChange={(e) => setSearchQuery(e.target.value)}
                            placeholder="Search docs, endpoints, CLI..."
                            className="docs-search-input"
                            aria-label="Search documentation"
                        />
                        {isSearching ? (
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

                    {isSearching ? (
                        <div>
                            <div className="docs-nav-section-title">Search Results ({searchResults.length})</div>
                            {searchResults.length === 0 ? (
                                <p className="text-xs text-muted-foreground px-2 py-2">No matching articles found.</p>
                            ) : (
                                <ul className="docs-nav-list">
                                    {searchResults.map(({ article: hit, snippet }) => (
                                        <li key={hit.id}>
                                            <button
                                                type="button"
                                                onClick={() => openArticle(hit.id)}
                                                className={`docs-nav-link ${hit.id === article.id ? "active" : ""}`}
                                            >
                                                <div className="font-semibold text-xs">{hit.meta.title}</div>
                                                <div className="text-[11px] text-muted-foreground line-clamp-2 mt-0.5">{snippet}</div>
                                            </button>
                                        </li>
                                    ))}
                                </ul>
                            )}
                        </div>
                    ) : (
                        sections.map((section) => {
                            const items = articlesBySection.get(section.id) ?? [];
                            if (items.length === 0) return null;
                            return (
                                <div key={section.id} className="docs-nav-section">
                                    <div className="docs-nav-section-title">{section.title}</div>
                                    <ul className="docs-nav-list">
                                        {items.map((item) => (
                                            <li key={item.id}>
                                                <button
                                                    type="button"
                                                    onClick={() => openArticle(item.id)}
                                                    className={`docs-nav-link ${item.id === article.id ? "active" : ""}`}
                                                >
                                                    {item.meta.title}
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
                        <span>{sectionMeta?.title ?? article.meta.section}</span>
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
                            {article.meta.audience.map((aud) => (
                                <span key={aud} className="docs-badge docs-badge-audience">
                                    {aud}
                                </span>
                            ))}
                            {article.meta.tags.map((tag) => (
                                <span key={tag} className="docs-badge">
                                    #{tag}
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
                        {article.headings.map((h) => (
                            <a key={h.id} href={`#${h.id}`} className={`docs-toc-link docs-toc-level-${h.level}`}>
                                {h.text}
                            </a>
                        ))}
                    </aside>
                ) : null}
            </div>
        </PageLayout>
    );
}
