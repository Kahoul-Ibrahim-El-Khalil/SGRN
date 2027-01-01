import DOC_BUNDLE from "virtual:datastore-docs";
import type { DocArticle, DocSectionMeta } from "virtual:datastore-docs";

export type { DocArticle, DocSectionMeta };

export interface ContextualHelpTarget {
    articleId: string;
    hash?: string;
    label: string;
}

export const CONTEXTUAL_HELP_TARGETS = {
    driveWorkspace: {
        articleId: "user-guide/workspace",
        label: "Drive workspace & file management guide",
    },
    uploadsDownloads: {
        articleId: "user-guide/uploads-downloads",
        label: "Upload limits, resumable transfers & downloads",
    },
    versionHistory: {
        articleId: "user-guide/versioning",
        label: "File versioning & retention guide",
    },
    encryption: {
        articleId: "user-guide/encryption",
        label: "Client-side & domain encryption guide",
    },
    userProfile: {
        articleId: "getting-started/first-login",
        label: "Profile, password & session management",
    },
    adminUsers: {
        articleId: "administration/users",
        label: "User administration & lifecycle guide",
    },
    adminDomains: {
        articleId: "administration/domains",
        label: "Domain hierarchy & encryption policies",
    },
    adminOrganisations: {
        articleId: "administration/organisations",
        label: "Organisation management guide",
    },
    adminServices: {
        articleId: "administration/automated-services",
        label: "Automated services & token rotation",
    },
    adminPermissions: {
        articleId: "administration/permissions",
        label: "Roles, domain permissions & RBAC",
    },
    adminQuotas: {
        articleId: "administration/quotas",
        label: "Storage & rate-limit quotas",
    },
    adminAuditLogs: {
        articleId: "administration/audit-logs",
        label: "Audit logs & hash-chain verification",
    },
    adminSessions: {
        articleId: "administration/sessions",
        label: "Live session monitoring & revocation",
    },
    adminWebhooks: {
        articleId: "administration/webhooks",
        label: "Event webhooks configuration",
    },
    adminSystemConfig: {
        articleId: "operations/configuration",
        label: "System configuration & hot-reload settings",
    },
    indexingSearch: {
        articleId: "architecture/indexing-pipeline",
        label: "Document indexing & full-text search",
    },
} as const satisfies Record<string, ContextualHelpTarget>;

export type ContextualHelpKey = keyof typeof CONTEXTUAL_HELP_TARGETS;

const article_by_id = new Map<string, DocArticle>(DOC_BUNDLE.articles.map((t_a) => [t_a.id, t_a]));
const article_by_source_path = new Map<string, DocArticle>(DOC_BUNDLE.articles.map((t_a) => [t_a.sourcePath, t_a]));
const section_by_id = new Map<string, DocSectionMeta>(DOC_BUNDLE.sections.map((t_s) => [t_s.id, t_s]));

export function getSections(): readonly DocSectionMeta[] {
    return DOC_BUNDLE.sections;
}

export function getAllArticles(): readonly DocArticle[] {
    return DOC_BUNDLE.articles;
}

export function getArticleById(t_id: string | undefined): DocArticle | undefined {
    if (!t_id) return DOC_BUNDLE.articles[0];
    const clean = t_id.replace(/^\/+|\/+$/g, "");
    if (!clean) return DOC_BUNDLE.articles[0];
    return article_by_id.get(clean);
}

export function getSectionMeta(t_section_id: string): DocSectionMeta | undefined {
    return section_by_id.get(t_section_id);
}

export function getDocAssetUrl(t_asset_key: string): string | undefined {
    return DOC_BUNDLE.assets[t_asset_key];
}

export function getAdjacentArticles(t_article_id: string): { prev?: DocArticle; next?: DocArticle } {
    const idx = DOC_BUNDLE.articles.findIndex((t_a) => t_a.id === t_article_id);
    if (idx === -1) return {};
    return {
        prev: idx > 0 ? DOC_BUNDLE.articles[idx - 1] : undefined,
        next: idx < DOC_BUNDLE.articles.length - 1 ? DOC_BUNDLE.articles[idx + 1] : undefined,
    };
}

function normalizePosixPath(t_parts: string[]): string {
    const stack: string[] = [];
    for (const part of t_parts) {
        if (!part || part === ".") continue;
        if (part === "..") {
            stack.pop();
        } else {
            stack.push(part);
        }
    }
    return stack.join("/");
}

export function resolveInternalDocLink(t_from_source_path: string, t_href: string): { articleId: string; hash?: string } | null {
    if (/^(https?:|mailto:|tel:|data:)/i.test(t_href)) return null;

    if (t_href.startsWith("#")) {
        const current = article_by_source_path.get(t_from_source_path);
        if (!current) return null;
        return { articleId: current.id, hash: t_href.slice(1) };
    }

    const [path_part, hash_part] = t_href.split("#");
    if (!path_part.endsWith(".md")) return null;

    const dir_parts = t_from_source_path.includes("/") ? t_from_source_path.split("/").slice(0, -1) : [];
    const resolved = normalizePosixPath([...dir_parts, ...path_part.split("/")]);
    const target = article_by_source_path.get(resolved);
    if (!target) return null;
    return { articleId: target.id, hash: hash_part };
}

export function resolveDocImageSrc(t_from_source_path: string, t_src: string): string {
    if (/^(https?:|data:)/i.test(t_src)) return t_src;
    const dir_parts = t_from_source_path.includes("/") ? t_from_source_path.split("/").slice(0, -1) : [];
    const resolved = normalizePosixPath([...dir_parts, ...t_src.split("/")]);
    return DOC_BUNDLE.assets[`asset://${resolved}`] ?? t_src;
}

export interface DocSearchResult {
    article: DocArticle;
    score: number;
    snippet: string;
}

export function searchArticles(t_query: string): DocSearchResult[] {
    const trimmed = t_query.trim().toLowerCase();
    if (!trimmed) return [];
    const terms = trimmed.split(/\s+/).filter(Boolean);
    const results: DocSearchResult[] = [];

    for (const article of DOC_BUNDLE.articles) {
        const title_lower = article.meta.title.toLowerCase();
        const desc_lower = article.meta.description.toLowerCase();
        const tags_lower = article.meta.tags.map((t_t) => t_t.toLowerCase());
        const headings_lower = article.headings.map((t_h) => t_h.text.toLowerCase());
        const body_lower = article.plainText.toLowerCase();

        let score = 0;
        let matched_all = true;

        for (const term of terms) {
            let term_matched = false;
            if (title_lower.includes(term)) {
                score += title_lower === term ? 40 : 20;
                term_matched = true;
            }
            if (desc_lower.includes(term)) {
                score += 10;
                term_matched = true;
            }
            if (tags_lower.some((t_t) => t_t.includes(term))) {
                score += 12;
                term_matched = true;
            }
            if (headings_lower.some((t_h) => t_h.includes(term))) {
                score += 8;
                term_matched = true;
            }
            if (body_lower.includes(term)) {
                score += 3;
                term_matched = true;
            }
            if (!term_matched) {
                matched_all = false;
                break;
            }
        }

        if (!matched_all || score === 0) continue;

        let snippet = article.meta.description;
        const first_term = terms[0];
        const body_idx = body_lower.indexOf(first_term);
        if (body_idx !== -1) {
            const start = Math.max(0, body_idx - 45);
            const end = Math.min(article.plainText.length, body_idx + 110);
            snippet = (start > 0 ? "…" : "") + article.plainText.slice(start, end) + (end < article.plainText.length ? "…" : "");
        }

        results.push({ article, score, snippet });
    }

    return results.sort((t_a, t_b) => t_b.score - t_a.score || t_a.article.meta.title.localeCompare(t_b.article.meta.title));
}
