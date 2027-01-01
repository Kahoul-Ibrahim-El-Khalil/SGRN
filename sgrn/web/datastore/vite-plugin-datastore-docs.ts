import path from "node:path";
import type { Plugin, ViteDevServer } from "vite";
import { compileDatastoreDocs } from "./docs/docsEngine.ts";

const VIRTUAL_MODULE_ID = "virtual:datastore-docs";
const RESOLVED_VIRTUAL_MODULE_ID = "\0" + VIRTUAL_MODULE_ID;

export function datastoreDocsPlugin(t_docs_root_dir: string): Plugin {
    const abs_docs_root = path.resolve(t_docs_root_dir);

    const loadDocsModule = () => {
        const result = compileDatastoreDocs(abs_docs_root);
        if (result.errors.length > 0) {
            const formatted = result.errors.map((t_e) => `  - ${t_e.file}: ${t_e.message}`).join("\n");
            throw new Error(`[datastore-docs] Documentation validation failed:\n${formatted}`);
        }
        return `export const DOC_BUNDLE = ${JSON.stringify(result.bundle)};\nexport default DOC_BUNDLE;\n`;
    };

    return {
        name: "vite-plugin-datastore-docs",
        resolveId(t_id: string) {
            if (t_id === VIRTUAL_MODULE_ID) {
                return RESOLVED_VIRTUAL_MODULE_ID;
            }
            return null;
        },
        load(t_id: string) {
            if (t_id === RESOLVED_VIRTUAL_MODULE_ID) {
                return loadDocsModule();
            }
            return null;
        },
        configureServer(t_server: ViteDevServer) {
            t_server.watcher.add(abs_docs_root);
            const invalidate = (t_file: string) => {
                if (!t_file.startsWith(abs_docs_root)) return;
                const mod = t_server.moduleGraph.getModuleById(RESOLVED_VIRTUAL_MODULE_ID);
                if (mod) {
                    t_server.moduleGraph.invalidateModule(mod);
                    t_server.ws.send({ type: "full-reload", path: "*" });
                }
            };
            t_server.watcher.on("add", invalidate);
            t_server.watcher.on("change", invalidate);
            t_server.watcher.on("unlink", invalidate);
        },
    };
}
