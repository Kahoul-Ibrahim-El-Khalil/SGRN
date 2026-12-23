# SGRN build (xmake)

CMake has been removed; xmake is the only build system.

| Former CMake preset          | xmake                                                                         |
| ---------------------------- | ----------------------------------------------------------------------------- |
| `linux-static-release`       | `xmake f -p linux -m release -y && xmake`                                     |
| `linux` (dev, shared libs)   | `xmake f -p linux -m debug -k shared -y && xmake`                             |
| `win64-static-release`       | `xmake f -p mingw -a x86_64 -m release -y && xmake`                           |
| `linux-arm64-static-release` | `xmake f -p cross -a arm64 --cross=aarch64-linux-gnu- -m release -y && xmake` |
| `*-deps*` workflows          | automatic: `xmake require` builds/caches packages (`xmake/packages/`)         |

Options (`xmake f --name=value`): `datastore`, `torch`, `opc`, `tests`, `pch` (enabled by default), `native`, `ucrt`, `web`, `prompt_dashboard`,
`sanitize`, `torch_dir`, `torch_device`, `datastore_release`, `datastore_debug`, `auto_codegen`,
`docling`, `docling_dir`, `docling_models_dir`, `docling_build`, `docling_download_models`.

-- docling=y/n Enable document conversion via docling.rs C FFI (default: auto-detect from
docling-cpp checkout).
-- docling_dir=/path Root of a docling-cpp checkout (else $DOCLING_DIR/$DOCLING_ROOT).
-- docling_models_dir=/path ONNX models directory (default: <docling_dir>/.models).
-- docling_build=y/n Run cargo to build libdocling_ffi.a when missing (default: true).
-- docling_download_models=y/n
Download the ~867 MB ONNX models automatically when missing.

If docling is enabled but cargo is unavailable and no prebuilt libdocling_ffi.a is present,
the configure step will error. See `xmake/packages/sgrn_docling.lua` for the build logic.
Tests are compiled by default (`--tests=y`) and grouped as `tests/unit`,
`tests/integration`, `tests/database`, and `tests/benchmark`. Run a focused
group with `xmake test -g tests/unit -v`, or the complete suite with
`xmake test -g 'tests/*' -v`. Tasks: `xmake stage`, `xmake generate-views`,
`xmake crud-generate`.
Outputs: compiled binaries & test executables -> `.build/<plat>/<arch>/<mode>/`, generated headers -> `.build/gen/`.

Web build targets:

```bash
xmake build sgrn_datastore
xmake build gateway
xmake build sgrn_prompt_dashboard
```

`sgrn_datastore` builds both the embedded datastore dashboard and the prompt
React artifact. The prompt service remains a separate Python runtime; its
dashboard is copied into the deployment data directory during installation.
Use `xmake f --prompt_dashboard=n` to skip that artifact, or
`xmake f --web=n` to reuse existing frontend output.

LibTorch: found via `--torch_dir`, `$LIBTORCH`, conda, or the cache in `.prefix/libtorch-*`; otherwise the official prebuilt zip is downloaded there (`SGRN_TORCH_URL` overrides, `SGRN_TORCH_SHA256` verifies). Disable with `--torch=n`.
