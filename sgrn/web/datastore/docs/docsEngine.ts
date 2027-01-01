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

const VALID_SECTIONS = new Set<string>(DOC_SECTIONS.map((t_s) => t_s.id));
const VALID_AUDIENCES = new Set<string>(["user", "admin", "developer", "operator"]);

const IMAGE_MIME_MAP: Record<string, string> = {
    ".png": "image/png",
    ".jpg": "image/jpeg",
    ".jpeg": "image/jpeg",
    ".gif": "image/gif",
    ".svg": "image/svg+xml",
    ".webp": "image/webp",
};

export function slugifyHeading(t_text: string): string {
    let cleaned = t_text.toLowerCase().replace(/`([^`]*)`/g, "$1");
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

function stripQuotes(t_val: string): string {
    const trimmed = t_val.trim();
    if ((trimmed.startsWith('"') && trimmed.endsWith('"')) || (trimmed.startsWith("'") && trimmed.endsWith("'"))) {
        return trimmed.slice(1, -1);
    }
    return trimmed;
}

export function parseFrontmatter(t_raw: string): { data: Record<string, unknown>; body: string; hasFrontmatter: boolean } {
    const normalized = t_raw.replace(/\r\n/g, "\n");
    if (!normalized.startsWith("---\n")) {
        return { data: {}, body: normalized, hasFrontmatter: false };
    }
    const end_idx = normalized.indexOf("\n---\n", 4);
    if (end_idx === -1) {
        return { data: {}, body: normalized, hasFrontmatter: false };
    }

    const yaml_block = normalized.slice(4, end_idx);
    const body = normalized.slice(end_idx + 5);
    const data: Record<string, unknown> = {};

    const lines = yaml_block.split("\n");
    let current_array_key: string | null = null;

    for (const line of lines) {
        const trimmed = line.trim();
        if (!trimmed || trimmed.startsWith("#")) continue;

        if (trimmed.startsWith("- ") && current_array_key) {
            const arr = (data[current_array_key] as unknown[]) ?? [];
            arr.push(stripQuotes(trimmed.slice(2)));
            data[current_array_key] = arr;
            continue;
        }

        const colon_idx = line.indexOf(":");
        if (colon_idx === -1) continue;

        const key = line.slice(0, colon_idx).trim();
        const rest = line.slice(colon_idx + 1).trim();
        current_array_key = null;

        if (!rest) {
            data[key] = [];
            current_array_key = key;
        } else if (rest.startsWith("[") && rest.endsWith("]")) {
            const inner = rest.slice(1, -1).trim();
            data[key] = inner ? inner.split(",").map((t_item) => stripQuotes(t_item)) : [];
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

export function extractHeadings(t_markdown: string): DocHeading[] {
    const headings: DocHeading[] = [];
    const seen = new Map<string, number>();
    const lines = t_markdown.split("\n");
    let in_fence = false;
    let fence_char = "";

    for (const line of lines) {
        const trimmed = line.trim();
        if (/^(`{3,}|~{3,})/.test(trimmed)) {
            const marker = trimmed[0];
            if (!in_fence) {
                in_fence = true;
                fence_char = marker;
            } else if (marker === fence_char) {
                in_fence = false;
                fence_char = "";
            }
            continue;
        }
        if (in_fence) continue;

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

function stripMarkdownForSearch(t_markdown: string): string {
    return t_markdown
        .replace(/```[\s\S]*?```/g, " ")
        .replace(/`([^`]+)`/g, "$1")
        .replace(/!\[([^\]]*)\]\([^)]+\)/g, "$1")
        .replace(/\[([^\]]+)\]\([^)]+\)/g, "$1")
        .replace(/^#{1,6}\s+/gm, "")
        .replace(/[*_~>-]/g, " ")
        .replace(/\s+/g, " ")
        .trim();
}

export function relPathToArticleId(t_rel_posix: string): string {
    const no_ext = t_rel_posix.replace(/\.md$/i, "");
    if (no_ext === "README" || no_ext === "index") {
        return "overview";
    }
    if (no_ext.endsWith("/README")) {
        return no_ext.slice(0, -"/README".length);
    }
    return no_ext;
}

function walkMarkdownFiles(t_dir: string, t_base_dir: string, t_out: string[]): void {
    if (!fs.existsSync(t_dir)) return;
    const entries = fs.readdirSync(t_dir, { withFileTypes: true });
    for (const entry of entries) {
        if (entry.name.startsWith(".") || entry.name === "node_modules") continue;
        const full = path.join(t_dir, entry.name);
        if (entry.isDirectory()) {
            walkMarkdownFiles(full, t_base_dir, t_out);
        } else if (entry.isFile() && entry.name.endsWith(".md")) {
            t_out.push(path.relative(t_base_dir, full).replace(/\\/g, "/"));
        }
    }
}

function stripCodeForLinkScan(t_markdown: string): string {
    const lines = t_markdown.split("\n");
    const out: string[] = [];
    let in_fence = false;
    let fence_char = "";

    for (const line of lines) {
        const trimmed = line.trim();
        if (/^(`{3,}|~{3,})/.test(trimmed)) {
            const marker = trimmed[0];
            if (!in_fence) {
                in_fence = true;
                fence_char = marker;
            } else if (marker === fence_char) {
                in_fence = false;
                fence_char = "";
            }
            out.push("");
            continue;
        }
        if (in_fence) {
            out.push("");
        } else {
            out.push(line.replace(/`[^`]*`/g, ""));
        }
    }
    return out.join("\n");
}

export function compileDatastoreDocs(t_docs_root_dir: string): DocCompileResult {
    const errors: DocValidationError[] = [];
    const rel_files: string[] = [];
    walkMarkdownFiles(t_docs_root_dir, t_docs_root_dir, rel_files);
    rel_files.sort();

    const articles: DocArticle[] = [];
    const seen_ids = new Set<string>();
    const assets: Record<string, string> = {};

    for (const rel_posix of rel_files) {
        const abs_path = path.join(t_docs_root_dir, rel_posix);
        const raw = fs.readFileSync(abs_path, "utf-8");
        const { data, body, hasFrontmatter: has_frontmatter } = parseFrontmatter(raw);

        if (!has_frontmatter) {
            errors.push({ file: rel_posix, message: "Missing YAML frontmatter block (--- ... ---)." });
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

        if (!title) errors.push({ file: rel_posix, message: "Frontmatter missing required 'title'." });
        if (!description) errors.push({ file: rel_posix, message: "Frontmatter missing required 'description'." });
        if (!VALID_SECTIONS.has(section)) {
            errors.push({ file: rel_posix, message: `Invalid or missing 'section': '${section}'.` });
        }
        if (Number.isNaN(order)) {
            errors.push({ file: rel_posix, message: "Frontmatter missing numeric 'order'." });
        }
        if (audience.length === 0) {
            errors.push({ file: rel_posix, message: "Frontmatter missing non-empty 'audience' list." });
        } else {
            for (const a of audience) {
                if (!VALID_AUDIENCES.has(a)) {
                    errors.push({ file: rel_posix, message: `Invalid audience '${a}' in frontmatter.` });
                }
            }
        }

        const id = relPathToArticleId(rel_posix);
        if (seen_ids.has(id)) {
            errors.push({ file: rel_posix, message: `Duplicate article identifier '${id}'.` });
            continue;
        }
        seen_ids.add(id);

        const headings = extractHeadings(body);
        articles.push({
            id,
            slug: id,
            sourcePath: rel_posix,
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

    const article_map = new Map<string, DocArticle>(articles.map((t_a) => [t_a.id, t_a]));
    const source_path_to_id = new Map<string, string>(articles.map((t_a) => [t_a.sourcePath, t_a.id]));

    // Validate internal markdown links & bundle local image assets
    const link_re = /(!?)\[[^\]]*\]\(([^)\s]+)(?:\s+"[^"]*")?\)/g;
    for (const article of articles) {
        const scanned = stripCodeForLinkScan(article.content);
        const current_dir = path.posix.dirname(article.sourcePath);
        let match: RegExpExecArray | null;
        link_re.lastIndex = 0;

        while ((match = link_re.exec(scanned)) !== null) {
            const is_image = match[1] === "!";
            const raw_target = match[2];

            if (/^(https?:|mailto:|tel:|data:)/i.test(raw_target)) {
                continue;
            }

            if (raw_target.startsWith("#")) {
                const anchor = raw_target.slice(1);
                if (!article.headings.some((t_h) => t_h.id === anchor)) {
                    errors.push({
                        file: article.sourcePath,
                        message: `Broken local heading anchor '${raw_target}'.`,
                    });
                }
                continue;
            }

            const [target_path_part, hash_part] = raw_target.split("#");
            const resolved_rel = path.posix.normalize(
                current_dir === "." ? target_path_part : path.posix.join(current_dir, target_path_part),
            );

            if (is_image) {
                const abs_docs_root = path.resolve(t_docs_root_dir);
                const abs_img = path.resolve(abs_docs_root, resolved_rel);
                const ext = path.extname(abs_img).toLowerCase();
                let loaded_b64: string | null = null;
                if (abs_img.startsWith(abs_docs_root + path.sep) && IMAGE_MIME_MAP[ext]) {
                    let fd: number | null = null;
                    try {
                        fd = fs.openSync(abs_img, "r");
                        if (fs.fstatSync(fd).isFile()) {
                            const key = `asset://${resolved_rel}`;
                            if (!assets[key]) {
                                loaded_b64 = fs.readFileSync(fd).toString("base64");
                                assets[key] = `data:${IMAGE_MIME_MAP[ext]};base64,${loaded_b64}`;
                            } else {
                                loaded_b64 = "";
                            }
                        }
                    } catch {
                        loaded_b64 = null;
                    } finally {
                        if (fd !== null) {
                            fs.closeSync(fd);
                        }
                    }
                }
                if (loaded_b64 === null) {
                    errors.push({
                        file: article.sourcePath,
                        message: `Missing or unsupported image asset '${raw_target}' (resolved: '${resolved_rel}').`,
                    });
                }
                continue;
            }

            if (target_path_part.endsWith(".md")) {
                if (resolved_rel.startsWith("..")) {
                    // Link outside documentation/datastore/ (e.g., to sgrn/lib/...): verify file exists on disk
                    const abs_target = path.resolve(t_docs_root_dir, resolved_rel);
                    if (!fs.existsSync(abs_target)) {
                        errors.push({
                            file: article.sourcePath,
                            message: `Broken external-repo Markdown link '${raw_target}'.`,
                        });
                    }
                    continue;
                }
                const target_id = source_path_to_id.get(resolved_rel);
                const target_article = target_id ? article_map.get(target_id) : undefined;
                if (!target_article) {
                    errors.push({
                        file: article.sourcePath,
                        message: `Broken internal Markdown link '${raw_target}' (resolved: '${resolved_rel}').`,
                    });
                    continue;
                }
                if (hash_part && !target_article.headings.some((t_h) => t_h.id === hash_part)) {
                    errors.push({
                        file: article.sourcePath,
                        message: `Broken heading anchor '#${hash_part}' in link '${raw_target}'.`,
                    });
                }
            } else {
                // Non-md relative file (e.g. openapi.yaml)
                const abs_other = path.resolve(t_docs_root_dir, resolved_rel);
                if (!fs.existsSync(abs_other)) {
                    errors.push({
                        file: article.sourcePath,
                        message: `Broken relative file link '${raw_target}' (resolved: '${resolved_rel}').`,
                    });
                }
            }
        }
    }

    const section_order_map = new Map<string, number>(DOC_SECTIONS.map((t_s) => [t_s.id, t_s.order]));
    const visible_articles = articles
        .filter((t_a) => !t_a.meta.hidden)
        .sort((t_a, t_b) => {
            const sa = section_order_map.get(t_a.meta.section) ?? 99;
            const sb = section_order_map.get(t_b.meta.section) ?? 99;
            if (sa !== sb) return sa - sb;
            if (t_a.meta.order !== t_b.meta.order) return t_a.meta.order - t_b.meta.order;
            return t_a.meta.title.localeCompare(t_b.meta.title);
        });

    return {
        bundle: {
            sections: [...DOC_SECTIONS],
            articles: visible_articles,
            assets,
        },
        errors,
    };
}
