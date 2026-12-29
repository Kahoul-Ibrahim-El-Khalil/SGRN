# sgrn/web — embedded web UIs

One directory per UI. The gateway and datastore are built by **xmake + Bun +
Vite** and baked into their server binaries as Zstd-compressed assets. The
prompt dashboard uses the same build pipeline but is served by the independent
Python prompt service from its deployment directory. Nginx exposes the three
products only under the authenticated `/sgrn/` namespace.

`node_modules/`, `dist/`, and `build/` are git-ignored regenerables.

## Directories

| Directory        | Stack         | Served by                             | Output dir | Embedded as                                                 |
| ---------------- | ------------- | ------------------------------------- | ---------- | ----------------------------------------------------------- |
| **`datastore/`** | React + Vite  | Drogon (`sgrn_datastore`)             | `build/`   | `.build/gen/datastore/dashboard/web_assets.hpp`             |
| **`gateway/`**   | Svelte + Vite | Crow (`gateway`)                      | `dist/`    | `.build/gen/gateway/web/web_assets.hpp`                     |
| **`platform/`**  | React + Vite  | Drogon (`sgrn_platform`)              | `build/`   | `.build/gen/platform/dashboard/web_assets.hpp`              |
| **`prompt/`**    | React + Vite  | Python (`sgrn-prompt`)                | `build/`   | `.build/gen/prompt/dashboard/prompt_web_assets.hpp`         |
| **`shared/`**    | CSS + TS      | Imported by `platform/` and `prompt/` | —          | Tracked via `extra_dirs` in `xmake/modules/sgrn/assets.lua` |

`platform/`, `prompt/`, and `datastore/` share the same industrial design system (sharp `0px` corners, `52px` top toolbar, compact centered Sign-In window, synced `localStorage["theme"]`). `gateway/` remains intentionally independent.

`sgrn/web/shared/` provides:

- `sgrn-ui.css` — shared tokens (mirroring `datastore/src/layers/tokens.css`), topbar, buttons, inputs, panels, badges, and centered Sign-In window.
- `auth.ts` — `readStoredToken()`, `saveStoredToken()`, and `clearStoredToken()` keeping `sessionStorage`, `localStorage`, and `SGRN_SESSION` cookie in sync.

TypeScript bindings consumed at build time:

- Dashboard: `@sgrn/types` (`sgrn/typescript/types/`)
- Gateway: `@sgrn/gateway` (`sgrn/typescript/gateway/`)

## Why Bun is required

Xmake does **not** call `npm` or `pnpm`. The build graph runs:

```text
bun install          # dashboard only, when lockfiles change
bun run build        # Vite production bundle for both UIs
```

You must have [Bun](https://bun.sh) on `PATH` when building
`sgrn_datastore`, `sgrn_gateway`, or `sgrn_prompt_dashboard`. After Vite succeeds, Python
`scripts/generate_embedded_assets.py` compresses each file into C++ headers
(needs `pip install zstandard` or the SGRN conda env).

Normal workflow — edit UI sources, then:

```bash
xmake build sgrn_datastore                           # datastore + embedded UI + prompt SPA
xmake build gateway                                  # gateway SPA
xmake build sgrn_prompt_dashboard                    # prompt SPA
```

Never commit `web_assets.hpp`; it lives under the xmake **build directory** only.

## How embedding works at runtime

1. Vite emits static files (`index.html`, hashed JS/CSS under `assets/`).
2. `generate_embedded_assets.py` reads each file, Zstd-compresses it, and
   writes per-file headers plus a master `web_assets.hpp` with an
   `AssetRegistry` (`sgrn::EmbeddedAsset` array in `.rodata`).
3. The server registers **one GET route per virtual path** (e.g. `/index.html`,
   `/assets/index-abc123.js`).
4. Requests with `Accept-Encoding: zstd` receive compressed bytes directly;
   others get one-time decompress + cached `HttpResponse`.

**Datastore:** the dashboard is embedded in `sgrn_datastore`; the platform Nginx
mount is `https://host/sgrn/datastore/`. `registerDashboardAssets()` also aliases
`GET /` to `index.html` when present.

**Gateway:** built with base `/`; runtime patches `index.html` for subpath
deploy using nginx `X-Forwarded-Prefix` (see `gateway/adapters/http/assets.cpp`).

**Prompt:** xmake assembles the Vite `build/` output into the generated
`prompt_web_assets.hpp`; `sgrn install` extracts those assets to
`<data-dir>/prompt/dashboard`. The Python prompt service serves that directory
and Nginx reverse-proxies it at `/sgrn/prompt/`; the compatibility helper
`scripts/install_prompt_dashboard.py` remains available for standalone
installs. The old `/prompt/` public route is closed.

Full pipeline tables: [`generators/README.md` — Embedded VFS](../lib/datastore/scripts/generators/README.md#embedded-vfs-asset-generators-scripts).

## Frontend development (datastore dashboard)

Feature work checklist:

1. API paths → `sgrn/web/datastore/src/backend/endpoints.ts`
2. Fetch wrapper → `src/backend/api/fetcher.ts` (`authenticatedFetch`)
3. Pages/components → `src/pages/…`
4. Rebuild binary to refresh embedded assets (see above)

Generated CRUD APIs (`/api/v1/domains`, `/api/v1/users`, …) use PostgREST-style
query filters — documented in [`documentation/datastore/crud_views.md`](../../documentation/datastore/crud_views.md).

Broader backend + SQL + scope boundaries:
[`documentation/datastore/development.md`](../../documentation/datastore/development.md).

## Xmake entry points

- Web asset orchestration: `xmake/modules/sgrn/assets.lua`
- Datastore and prompt build hooks: `sgrn/apps/xmake.lua`
- Web options: `xmake/options.lua` (`web`, `prompt_dashboard`)
