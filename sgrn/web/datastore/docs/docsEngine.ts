import fs from "node:fs";
import path from "node:path";

export type DocAudience = "user" | "admin" | "developer" | "operator";

export type DocSectionId = "overview" | "getting-started" | "user-guide" | "administration" | "api" | "sdk" | "operations" | "architecture";

export interface DocSectionMeta {
    id: DocSectionId;
    title: string;
    description: string;
    order: number;
}

export interface DocHeading {
    level: number;
    text: string;
    id: string;
}

export interface DocFrontmatter {
    title: string;
    description: string;
    section: DocSectionId;
    audience: DocAudience[];
    tags: string[];
    order: number;
    related_route?: string;
    hidden?: boolean;
}

export interface DocArticle {
    id: string;
    slug: string;
    sourcePath: string;
    meta: DocFrontmatter;
    content: string;
    headings: DocHeading[];
    plainText: string;
}

export interface DocBundle {
    sections: DocSectionMeta[];
    articles: DocArticle[];
    assets: Record<string, string>;
}

export interface DocValidationError {
    file: string;
    message: string;
}

export interface DocCompileResult {
    bundle: DocBundle;
    errors: DocValidationError[];
}

export const DOC_SECTIONS: readonly DocSectionMeta[] = [
    { id: "overview", title: "Overview", description: "Introduction and documentation map", order: 0 },
    { id: "getting-started", title: "Getting Started", description: "Installation, configuration, and first steps", order: 1 },
    { id: "user-guide", title: "User Guide", description: "Drive workspace, uploads, versioning, and encryption", order: 2 },
    {
        id: "administration",
        title: "Administration",
        description: "Organisations, domains, users, services, RBAC, quotas, and audit",
        order: 3,
    },
    { id: "api", title: "HTTP API Reference", description: "REST endpoints, OpenAPI 3.1 contract, and generated CRUD", order: 4 },
    { id: "sdk", title: "SDK & CLI", description: "C++ SDK, Datastore Shell CLI, and AngelScript automation", order: 5 },
    {
        id: "operations",
        title: "Operations & Deployment",
        description: "Production setup, migrations, backup, and troubleshooting",
        order: 6,
    },
    {
        id: "architecture",
        title: "Architecture & Internals",
        description: "Storage model, versioning, authentication, and indexing",
        order: 7,
    },
];

const VALID_SECTIONS = new Set<string>(DOC_SECTIONS.map((s) => s.id));
const VALID_AUDIENCES = new Set<string>(["user", "admin", "developer", "operator"]);

const IMAGE_MIME_MAP: Record<string, string> = {
    ".png": "image/png",
    ".jpg": "image/jpeg",
    ".jpeg": "image/jpeg",
    ".gif": "image/gif",
    ".svg": "image/svg+xml",
    ".webp": "image/webp",
};

export function slugifyHeading(text: string): string {
    let cleaned = text.toLowerCase().replace(/`([^`]*)`/g, "$1");
    let prev: string;
    do {
        prev = cleaned;
        cleaned = cleaned.replace(/<[^>]+>/g, "");
    } while (cleaned !== prev);
    return cleaned
        .replace(/[^\p{L}\p{N}\s-]/gu, "")
        .trim()
        .replace(/\s+/g, "-")
        .replace(/-+/g, "-");
}

function stripQuotes(val: string): string {
    const trimmed = val.trim();
    if ((trimmed.startsWith('"') && trimmed.endsWith('"')) || (trimmed.startsWith("'") && trimmed.endsWith("'"))) {
        return trimmed.slice(1, -1);
    }
    return trimmed;
}

export function parseFrontmatter(raw: string): { data: Record<string, unknown>; body: string; hasFrontmatter: boolean } {
    const normalized = raw.replace(/\r\n/g, "\n");
    if (!normalized.startsWith("---\n")) {
        return { data: {}, body: normalized, hasFrontmatter: false };
    }
    const endIdx = normalized.indexOf("\n---\n", 4);
    if (endIdx === -1) {
        return { data: {}, body: normalized, hasFrontmatter: false };
    }

    const yamlBlock = normalized.slice(4, endIdx);
    const body = normalized.slice(endIdx + 5);
    const data: Record<string, unknown> = {};

    const lines = yamlBlock.split("\n");
    let currentArrayKey: string | null = null;

    for (const line of lines) {
        const trimmed = line.trim();
        if (!trimmed || trimmed.startsWith("#")) continue;

        if (trimmed.startsWith("- ") && currentArrayKey) {
            const arr = (data[currentArrayKey] as unknown[]) ?? [];
            arr.push(stripQuotes(trimmed.slice(2)));
            data[currentArrayKey] = arr;
            continue;
        }

        const colonIdx = line.indexOf(":");
        if (colonIdx === -1) continue;

        const key = line.slice(0, colonIdx).trim();
        const rest = line.slice(colonIdx + 1).trim();
        currentArrayKey = null;

        if (!rest) {
            data[key] = [];
            currentArrayKey = key;
        } else if (rest.startsWith("[") && rest.endsWith("]")) {
            const inner = rest.slice(1, -1).trim();
            data[key] = inner ? inner.split(",").map((item) => stripQuotes(item)) : [];
        } else if (rest === "true") {
            data[key] = true;
        } else if (rest === "false") {
            data[key] = false;
        } else if (/^-?\d+(\.\d+)?$/.test(rest)) {
            data[key] = Number(rest);
        } else {
            data[key] = stripQuotes(rest);
        }
    }

    return { data, body, hasFrontmatter: true };
}

export function extractHeadings(markdown: string): DocHeading[] {
    const headings: DocHeading[] = [];
    const seen = new Map<string, number>();
    const lines = markdown.split("\n");
    let inFence = false;
    let fenceChar = "";

    for (const line of lines) {
        const trimmed = line.trim();
        if (/^(`{3,}|~{3,})/.test(trimmed)) {
            const marker = trimmed[0];
            if (!inFence) {
                inFence = true;
                fenceChar = marker;
            } else if (marker === fenceChar) {
                inFence = false;
                fenceChar = "";
            }
            continue;
        }
        if (inFence) continue;

        const match = /^(#{1,4})\s+(.+?)(?:\s+#+)?$/.exec(trimmed);
        if (!match) continue;

        const level = match[1].length;
        const text = match[2].trim();
        const base = slugifyHeading(text) || "section";
        const count = seen.get(base) ?? 0;
        seen.set(base, count + 1);
        const id = count === 0 ? base : `${base}-${count}`;

        headings.push({ level, text, id });
    }

    return headings;
}

function stripMarkdownForSearch(markdown: string): string {
    return markdown
        .replace(/```[\s\S]*?```/g, " ")
        .replace(/`([^`]+)`/g, "$1")
        .replace(/!\[([^\]]*)\]\([^)]+\)/g, "$1")
        .replace(/\[([^\]]+)\]\([^)]+\)/g, "$1")
        .replace(/^#{1,6}\s+/gm, "")
        .replace(/[*_~>-]/g, " ")
        .replace(/\s+/g, " ")
        .trim();
}

export function relPathToArticleId(relPosix: string): string {
    const noExt = relPosix.replace(/\.md$/i, "");
    if (noExt === "README" || noExt === "index") {
        return "overview";
    }
    if (noExt.endsWith("/README")) {
        return noExt.slice(0, -"/README".length);
    }
    return noExt;
}

function walkMarkdownFiles(dir: string, baseDir: string, out: string[]): void {
    if (!fs.existsSync(dir)) return;
    const entries = fs.readdirSync(dir, { withFileTypes: true });
    for (const entry of entries) {
        if (entry.name.startsWith(".") || entry.name === "node_modules") continue;
        const full = path.join(dir, entry.name);
        if (entry.isDirectory()) {
            walkMarkdownFiles(full, baseDir, out);
        } else if (entry.isFile() && entry.name.endsWith(".md")) {
            out.push(path.relative(baseDir, full).replace(/\\/g, "/"));
        }
    }
}

function stripCodeForLinkScan(markdown: string): string {
    const lines = markdown.split("\n");
    const out: string[] = [];
    let inFence = false;
    let fenceChar = "";

    for (const line of lines) {
        const trimmed = line.trim();
        if (/^(`{3,}|~{3,})/.test(trimmed)) {
            const marker = trimmed[0];
            if (!inFence) {
                inFence = true;
                fenceChar = marker;
            } else if (marker === fenceChar) {
                inFence = false;
                fenceChar = "";
            }
            out.push("");
            continue;
        }
        if (inFence) {
            out.push("");
        } else {
            out.push(line.replace(/`[^`]*`/g, ""));
        }
    }
    return out.join("\n");
}

export function compileDatastoreDocs(docsRootDir: string): DocCompileResult {
    const errors: DocValidationError[] = [];
    const relFiles: string[] = [];
    walkMarkdownFiles(docsRootDir, docsRootDir, relFiles);
    relFiles.sort();

    const articles: DocArticle[] = [];
    const seenIds = new Set<string>();
    const assets: Record<string, string> = {};

    for (const relPosix of relFiles) {
        const absPath = path.join(docsRootDir, relPosix);
        const raw = fs.readFileSync(absPath, "utf-8");
        const { data, body, hasFrontmatter } = parseFrontmatter(raw);

        if (!hasFrontmatter) {
            errors.push({ file: relPosix, message: "Missing YAML frontmatter block (--- ... ---)." });
            continue;
        }

        const title = typeof data.title === "string" ? data.title.trim() : "";
        const description = typeof data.description === "string" ? data.description.trim() : "";
        const section = typeof data.section === "string" ? data.section.trim() : "";
        const order = typeof data.order === "number" ? data.order : NaN;
        const audience = Array.isArray(data.audience) ? data.audience.map(String) : [];
        const tags = Array.isArray(data.tags) ? data.tags.map(String) : [];
        const relatedRoute = typeof data.related_route === "string" ? data.related_route.trim() : undefined;
        const hidden = data.hidden === true;

        if (!title) errors.push({ file: relPosix, message: "Frontmatter missing required 'title'." });
        if (!description) errors.push({ file: relPosix, message: "Frontmatter missing required 'description'." });
        if (!VALID_SECTIONS.has(section)) {
            errors.push({ file: relPosix, message: `Invalid or missing 'section': '${section}'.` });
        }
        if (Number.isNaN(order)) {
            errors.push({ file: relPosix, message: "Frontmatter missing numeric 'order'." });
        }
        if (audience.length === 0) {
            errors.push({ file: relPosix, message: "Frontmatter missing non-empty 'audience' list." });
        } else {
            for (const a of audience) {
                if (!VALID_AUDIENCES.has(a)) {
                    errors.push({ file: relPosix, message: `Invalid audience '${a}' in frontmatter.` });
                }
            }
        }

        const id = relPathToArticleId(relPosix);
        if (seenIds.has(id)) {
            errors.push({ file: relPosix, message: `Duplicate article identifier '${id}'.` });
            continue;
        }
        seenIds.add(id);

        const headings = extractHeadings(body);
        articles.push({
            id,
            slug: id,
            sourcePath: relPosix,
            meta: {
                title: title || id,
                description,
                section: (VALID_SECTIONS.has(section) ? section : "overview") as DocSectionId,
                audience: audience as DocAudience[],
                tags,
                order: Number.isNaN(order) ? 999 : order,
                related_route: relatedRoute,
                hidden,
            },
            content: body.trim(),
            headings,
            plainText: stripMarkdownForSearch(body),
        });
    }

    const articleMap = new Map<string, DocArticle>(articles.map((a) => [a.id, a]));
    const sourcePathToId = new Map<string, string>(articles.map((a) => [a.sourcePath, a.id]));

    // Validate internal markdown links & bundle local image assets
    const linkRe = /(!?)\[[^\]]*\]\(([^)\s]+)(?:\s+"[^"]*")?\)/g;
    for (const article of articles) {
        const scanned = stripCodeForLinkScan(article.content);
        const currentDir = path.posix.dirname(article.sourcePath);
        let match: RegExpExecArray | null;
        linkRe.lastIndex = 0;

        while ((match = linkRe.exec(scanned)) !== null) {
            const isImage = match[1] === "!";
            const rawTarget = match[2];

            if (/^(https?:|mailto:|tel:|data:)/i.test(rawTarget)) {
                continue;
            }

            if (rawTarget.startsWith("#")) {
                const anchor = rawTarget.slice(1);
                if (!article.headings.some((h) => h.id === anchor)) {
                    errors.push({
                        file: article.sourcePath,
                        message: `Broken local heading anchor '${rawTarget}'.`,
                    });
                }
                continue;
            }

            const [targetPathPart, hashPart] = rawTarget.split("#");
            const resolvedRel = path.posix.normalize(currentDir === "." ? targetPathPart : path.posix.join(currentDir, targetPathPart));

            if (isImage) {
                const absDocsRoot = path.resolve(docsRootDir);
                const absImg = path.resolve(absDocsRoot, resolvedRel);
                const ext = path.extname(absImg).toLowerCase();
                let loadedB64: string | null = null;
                if (absImg.startsWith(absDocsRoot + path.sep) && IMAGE_MIME_MAP[ext]) {
                    let fd: number | null = null;
                    try {
                        fd = fs.openSync(absImg, "r");
                        if (fs.fstatSync(fd).isFile()) {
                            const key = `asset://${resolvedRel}`;
                            if (!assets[key]) {
                                loadedB64 = fs.readFileSync(fd).toString("base64");
                                assets[key] = `data:${IMAGE_MIME_MAP[ext]};base64,${loadedB64}`;
                            } else {
                                loadedB64 = "";
                            }
                        }
                    } catch {
                        loadedB64 = null;
                    } finally {
                        if (fd !== null) {
                            fs.closeSync(fd);
                        }
                    }
                }
                if (loadedB64 === null) {
                    errors.push({
                        file: article.sourcePath,
                        message: `Missing or unsupported image asset '${rawTarget}' (resolved: '${resolvedRel}').`,
                    });
                }
                continue;
            }

            if (targetPathPart.endsWith(".md")) {
                if (resolvedRel.startsWith("..")) {
                    // Link outside documentation/datastore/ (e.g., to sgrn/lib/...): verify file exists on disk
                    const absTarget = path.resolve(docsRootDir, resolvedRel);
                    if (!fs.existsSync(absTarget)) {
                        errors.push({
                            file: article.sourcePath,
                            message: `Broken external-repo Markdown link '${rawTarget}'.`,
                        });
                    }
                    continue;
                }
                const targetId = sourcePathToId.get(resolvedRel);
                const targetArticle = targetId ? articleMap.get(targetId) : undefined;
                if (!targetArticle) {
                    errors.push({
                        file: article.sourcePath,
                        message: `Broken internal Markdown link '${rawTarget}' (resolved: '${resolvedRel}').`,
                    });
                    continue;
                }
                if (hashPart && !targetArticle.headings.some((h) => h.id === hashPart)) {
                    errors.push({
                        file: article.sourcePath,
                        message: `Broken heading anchor '#${hashPart}' in link '${rawTarget}'.`,
                    });
                }
            } else {
                // Non-md relative file (e.g. openapi.yaml)
                const absOther = path.resolve(docsRootDir, resolvedRel);
                if (!fs.existsSync(absOther)) {
                    errors.push({
                        file: article.sourcePath,
                        message: `Broken relative file link '${rawTarget}' (resolved: '${resolvedRel}').`,
                    });
                }
            }
        }
    }

    const sectionOrderMap = new Map<string, number>(DOC_SECTIONS.map((s) => [s.id, s.order]));
    const visibleArticles = articles
        .filter((a) => !a.meta.hidden)
        .sort((a, b) => {
            const sa = sectionOrderMap.get(a.meta.section) ?? 99;
            const sb = sectionOrderMap.get(b.meta.section) ?? 99;
            if (sa !== sb) return sa - sb;
            if (a.meta.order !== b.meta.order) return a.meta.order - b.meta.order;
            return a.meta.title.localeCompare(b.meta.title);
        });

    return {
        bundle: {
            sections: [...DOC_SECTIONS],
            articles: visibleArticles,
            assets,
        },
        errors,
    };
}
