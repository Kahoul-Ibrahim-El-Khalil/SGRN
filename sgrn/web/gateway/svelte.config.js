import path from "node:path";
import { fileURLToPath } from "node:url";
import { vitePreprocess } from "@sveltejs/vite-plugin-svelte";
import { mdsvex } from "mdsvex";

const __dirname = path.dirname(fileURLToPath(import.meta.url));

/** @type {import('@sveltejs/vite-plugin-svelte').SvelteConfig} */
const config = {
  extensions: [".svelte", ".md"],
  preprocess: [
    vitePreprocess(),
    mdsvex({
      extensions: [".md"],
      layout: {
        _: path
          .resolve(__dirname, "src/layouts/DocsLayout.svelte")
          .replace(/\\/g, "/"),
      },
    }),
  ],
};

export default config;
