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

const articleById = new Map<string, DocArticle>(DOC_BUNDLE.articles.map((a) => [a.id, a]));
const articleBySourcePath = new Map<string, DocArticle>(DOC_BUNDLE.articles.map((a) => [a.sourcePath, a]));
const sectionById = new Map<string, DocSectionMeta>(DOC_BUNDLE.sections.map((s) => [s.id, s]));

export function getSections(): readonly DocSectionMeta[] {
    return DOC_BUNDLE.sections;
}

export function getAllArticles(): readonly DocArticle[] {
    return DOC_BUNDLE.articles;
}

export function getArticleById(id: string | undefined): DocArticle | undefined {
    if (!id) return DOC_BUNDLE.articles[0];
    const clean = id.replace(/^\/+|\/+$/g, "");
    if (!clean) return DOC_BUNDLE.articles[0];
    return articleById.get(clean);
}

export function getSectionMeta(sectionId: string): DocSectionMeta | undefined {
    return sectionById.get(sectionId);
}

export function getDocAssetUrl(assetKey: string): string | undefined {
    return DOC_BUNDLE.assets[assetKey];
}

export function getAdjacentArticles(articleId: string): { prev?: DocArticle; next?: DocArticle } {
    const idx = DOC_BUNDLE.articles.findIndex((a) => a.id === articleId);
    if (idx === -1) return {};
    return {
        prev: idx > 0 ? DOC_BUNDLE.articles[idx - 1] : undefined,
        next: idx < DOC_BUNDLE.articles.length - 1 ? DOC_BUNDLE.articles[idx + 1] : undefined,
    };
}

function normalizePosixPath(parts: string[]): string {
    const stack: string[] = [];
    for (const part of parts) {
        if (!part || part === ".") continue;
        if (part === "..") {
            stack.pop();
        } else {
            stack.push(part);
        }
    }
    return stack.join("/");
}

export function resolveInternalDocLink(fromSourcePath: string, href: string): { articleId: string; hash?: string } | null {
    if (/^(https?:|mailto:|tel:|data:)/i.test(href)) return null;

    if (href.startsWith("#")) {
        const current = articleBySourcePath.get(fromSourcePath);
        if (!current) return null;
        return { articleId: current.id, hash: href.slice(1) };
    }

    const [pathPart, hashPart] = href.split("#");
    if (!pathPart.endsWith(".md")) return null;

    const dirParts = fromSourcePath.includes("/") ? fromSourcePath.split("/").slice(0, -1) : [];
    const resolved = normalizePosixPath([...dirParts, ...pathPart.split("/")]);
    const target = articleBySourcePath.get(resolved);
    if (!target) return null;
    return { articleId: target.id, hash: hashPart };
}

export function resolveDocImageSrc(fromSourcePath: string, src: string): string {
    if (/^(https?:|data:)/i.test(src)) return src;
    const dirParts = fromSourcePath.includes("/") ? fromSourcePath.split("/").slice(0, -1) : [];
    const resolved = normalizePosixPath([...dirParts, ...src.split("/")]);
    return DOC_BUNDLE.assets[`asset://${resolved}`] ?? src;
}

export interface DocSearchResult {
    article: DocArticle;
    score: number;
    snippet: string;
}

export function searchArticles(query: string): DocSearchResult[] {
    const trimmed = query.trim().toLowerCase();
    if (!trimmed) return [];
    const terms = trimmed.split(/\s+/).filter(Boolean);
    const results: DocSearchResult[] = [];

    for (const article of DOC_BUNDLE.articles) {
        const titleLower = article.meta.title.toLowerCase();
        const descLower = article.meta.description.toLowerCase();
        const tagsLower = article.meta.tags.map((t) => t.toLowerCase());
        const headingsLower = article.headings.map((h) => h.text.toLowerCase());
        const bodyLower = article.plainText.toLowerCase();

        let score = 0;
        let matchedAll = true;

        for (const term of terms) {
            let termMatched = false;
            if (titleLower.includes(term)) {
                score += titleLower === term ? 40 : 20;
                termMatched = true;
            }
            if (descLower.includes(term)) {
                score += 10;
                termMatched = true;
            }
            if (tagsLower.some((t) => t.includes(term))) {
                score += 12;
                termMatched = true;
            }
            if (headingsLower.some((h) => h.includes(term))) {
                score += 8;
                termMatched = true;
            }
            if (bodyLower.includes(term)) {
                score += 3;
                termMatched = true;
            }
            if (!termMatched) {
                matchedAll = false;
                break;
            }
        }

        if (!matchedAll || score === 0) continue;

        let snippet = article.meta.description;
        const firstTerm = terms[0];
        const bodyIdx = bodyLower.indexOf(firstTerm);
        if (bodyIdx !== -1) {
            const start = Math.max(0, bodyIdx - 45);
            const end = Math.min(article.plainText.length, bodyIdx + 110);
            snippet = (start > 0 ? "…" : "") + article.plainText.slice(start, end) + (end < article.plainText.length ? "…" : "");
        }

        results.push({ article, score, snippet });
    }

    return results.sort((a, b) => b.score - a.score || a.article.meta.title.localeCompare(b.article.meta.title));
}
