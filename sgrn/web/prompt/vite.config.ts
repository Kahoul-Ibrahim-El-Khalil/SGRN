import react from "@vitejs/plugin-react";
import { viteSingleFile } from "vite-plugin-singlefile";
import { defineConfig } from "vite";

export default defineConfig(({ command: t_command }) => ({
  plugins: [react(), viteSingleFile()],
  base: t_command === "serve" ? "/" : "/prompt/",
  build: {
    outDir: "build",
    emptyOutDir: true,
  },
  server: {
    port: 5174,
    proxy: {
      "/v1": {
        target: process.env.SGRN_PROMPT_DEV_URL ?? "http://127.0.0.1:8099",
        changeOrigin: true,
      },
    },
  },
}));
