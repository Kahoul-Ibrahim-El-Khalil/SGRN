import { describe, expect, test } from "bun:test";
import fs from "node:fs";
import path from "node:path";
import { compileDatastoreDocs, extractHeadings, parseFrontmatter, slugifyHeading } from "./docsEngine.ts";

const DOCS_ROOT = path.resolve(import.meta.dir, "../../../../documentation/datastore");
const CATALOG_PATH = path.resolve(import.meta.dir, "../src/docs/docsCatalog.ts");
const OPENAPI_PATH = path.join(DOCS_ROOT, "api/openapi.yaml");

describe("SGRN Datastore Documentation Pipeline", () => {
    test("discovers and validates all Markdown documents with zero structural errors", () => {
        const result = compileDatastoreDocs(DOCS_ROOT);
        if (result.errors.length > 0) {
            console.error("Documentation validation errors:", result.errors);
        }
        expect(result.errors).toEqual([]);
        expect(result.bundle.articles.length).toBeGreaterThanOrEqual(30);
    });

    test("assigns unique article IDs and valid sections", () => {
        const { bundle } = compileDatastoreDocs(DOCS_ROOT);
        const ids = new Set(bundle.articles.map((t_a) => t_a.id));
        expect(ids.size).toBe(bundle.articles.length);
        expect(ids.has("overview")).toBe(true);
        expect(ids.has("api/authentication")).toBe(true);
        expect(ids.has("sdk/cpp")).toBe(true);
    });

    test("every contextual help target in docsCatalog.ts points to a valid article", () => {
        const { bundle } = compileDatastoreDocs(DOCS_ROOT);
        const ids = new Set(bundle.articles.map((t_a) => t_a.id));
        const catalog_source = fs.readFileSync(CATALOG_PATH, "utf-8");
        const matches = [...catalog_source.matchAll(/articleId:\s*"([^"]+)"/g)];
        expect(matches.length).toBeGreaterThan(10);
        for (const m of matches) {
            expect(ids.has(m[1])).toBe(true);
        }
    });

    test("extracts headings and generates deterministic anchor slugs", () => {
        const md = "## User Sign-In\n\n```bash\n# comment inside code block\n```\n\n### Details\n### Details\n";
        const headings = extractHeadings(md);
        expect(headings).toEqual([
            { level: 2, text: "User Sign-In", id: "user-sign-in" },
            { level: 3, text: "Details", id: "details" },
            { level: 3, text: "Details", id: "details-1" },
        ]);
        expect(slugifyHeading("Resumable & Range Downloads")).toBe("resumable-range-downloads");
    });

    test("parses YAML frontmatter accurately", () => {
        const parsed = parseFrontmatter(
            "---\ntitle: Test\ndescription: Desc\nsection: api\naudience:\n  - developer\ntags: [a, b]\norder: 2\n---\n\n# Body\n",
        );
        expect(parsed.hasFrontmatter).toBe(true);
        expect(parsed.data.title).toBe("Test");
        expect(parsed.data.order).toBe(2);
        expect(parsed.data.audience).toEqual(["developer"]);
        expect(parsed.data.tags).toEqual(["a", "b"]);
        expect(parsed.body.trim()).toBe("# Body");
    });

    test("fails validation on broken internal links", () => {
        const tmp_dir = fs.mkdtempSync("/tmp/sgrn-doc-test-");
        try {
            fs.writeFileSync(
                path.join(tmp_dir, "README.md"),
                "---\ntitle: Root\ndescription: Root\nsection: overview\naudience: [user]\norder: 0\n---\n\nSee [Missing](./does-not-exist.md).\n",
            );
            const res = compileDatastoreDocs(tmp_dir);
            expect(res.errors.length).toBe(1);
            expect(res.errors[0].message).toContain("Broken internal Markdown link");
        } finally {
            fs.rmSync(tmp_dir, { recursive: true, force: true });
        }
    });

    test("OpenAPI 3.1.0 specification exists and covers core endpoints", () => {
        const raw = fs.readFileSync(OPENAPI_PATH, "utf-8");
        expect(raw).toContain("openapi: 3.1.0");
        expect(raw).toContain("/api/v1/auth/user/signin:");
        expect(raw).toContain("/api/v1/auth/automated-service/signin:");
        expect(raw).toContain("/api/v1/storage/upload/init:");
        expect(raw).toContain("/api/v1/storage/drive/list:");
        expect(raw).toContain("/api/v1/storage/files/versions:");
        expect(raw).toContain("/api/v1/search:");
        expect(raw).toContain("/api/v1/domains:");
    });
});
