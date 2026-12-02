import path from "node:path";
import type { Plugin, ViteDevServer } from "vite";
import { compileDatastoreDocs } from "./docs/docsEngine.ts";

const VIRTUAL_MODULE_ID = "virtual:datastore-docs";
const RESOLVED_VIRTUAL_MODULE_ID = "\0" + VIRTUAL_MODULE_ID;

export function datastoreDocsPlugin(docsRootDir: string): Plugin {
    const absDocsRoot = path.resolve(docsRootDir);

    const loadDocsModule = () => {
        const result = compileDatastoreDocs(absDocsRoot);
        if (result.errors.length > 0) {
            const formatted = result.errors.map((e) => `  - ${e.file}: ${e.message}`).join("\n");
            throw new Error(`[datastore-docs] Documentation validation failed:\n${formatted}`);
        }
        return `export const DOC_BUNDLE = ${JSON.stringify(result.bundle)};\nexport default DOC_BUNDLE;\n`;
    };

    return {
        name: "vite-plugin-datastore-docs",
        resolveId(id: string) {
            if (id === VIRTUAL_MODULE_ID) {
                return RESOLVED_VIRTUAL_MODULE_ID;
            }
            return null;
        },
        load(id: string) {
            if (id === RESOLVED_VIRTUAL_MODULE_ID) {
                return loadDocsModule();
            }
            return null;
        },
        configureServer(server: ViteDevServer) {
            server.watcher.add(absDocsRoot);
            const invalidate = (file: string) => {
                if (!file.startsWith(absDocsRoot)) return;
                const mod = server.moduleGraph.getModuleById(RESOLVED_VIRTUAL_MODULE_ID);
                if (mod) {
                    server.moduleGraph.invalidateModule(mod);
                    server.ws.send({ type: "full-reload", path: "*" });
                }
            };
            server.watcher.on("add", invalidate);
            server.watcher.on("change", invalidate);
            server.watcher.on("unlink", invalidate);
        },
    };
}
