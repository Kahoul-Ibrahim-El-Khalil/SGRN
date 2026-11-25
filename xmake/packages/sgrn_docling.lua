-- docling.rs C FFI — the `docling_ffi` static library plus its `docling.h`
-- header. This is the engine behind SGRN's document conversion / indexing
-- pipeline (storage uploads -> text -> index).
--
-- A "docling root" is either
--   a) a docling-cpp checkout (the reference integration):
--        <root>/third_party/docling.rs/Cargo.toml
--        <root>/third_party/docling.rs/crates/docling-ffi/include/docling.h
--        <root>/third_party/docling.rs/target/release/libdocling_ffi.a
--        <root>/.models/                              (runtime ONNX assets)
--   b) an installed layout:
--        <root>/include/docling.h
--        <root>/lib/libdocling_ffi.a
--
-- Root resolution order:
--   1. `xmake f --docling_dir=...`
--   2. $DOCLING_DIR / $DOCLING_ROOT
--   3. $(projectdir)/third_party/docling
--
-- The static library is built with cargo when missing and `--docling_build=y`
-- (the default). The ONNX models are *runtime* assets, not needed to link;
-- they are only fetched when `--docling_download_models=y` (867 MB).
package("docling_ffi")
    set_description("docling.rs C FFI (libdocling_ffi.a + docling.h)")

    on_fetch(function (package, opt)
        if not opt.system then return end

        import("core.project.config")
        import("lib.detect.find_program")

        local function nonempty(v)
            return type(v) == "string" and v ~= ""
        end

        local function resolve_root()
            local root = config.get("docling_dir")
            if nonempty(root) then return root end
            root = os.getenv("DOCLING_DIR") or os.getenv("DOCLING_ROOT")
            if nonempty(root) then return root end
            for _, candidate in ipairs({
                path.join(os.projectdir(), "third_party", "docling"),
            }) do
                if os.isdir(candidate) then return candidate end
            end
            return nil
        end

        local root = resolve_root() or path.join(os.projectdir(), "third_party", "docling")
        -- Cargo interprets --target-dir relative to its working directory;
        -- normalize the dependency root first so it cannot create a nested
        -- `third_party/docling/third_party/docling/target` tree.
        root = path.absolute(root)
        if not os.isdir(root) and config.get("docling_fetch") ~= false then
            local git = find_program("git")
            if not git then
                raise("docling_ffi: git is required to fetch " .. root
                    .. ". Install git, provide --docling_dir=/path, or use --docling_fetch=n.")
            end
            cprint("${color.build.object}[docling] cloning docling.rs into " .. root)
            os.mkdir(path.directory(root))
            os.execv(git, {"clone", "--depth", "1",
                "https://github.com/docling-project/docling.rs.git", root})
        end

        -- Detect a direct docling.rs checkout, wrapped docling-cpp layout, or
        -- an installed include/lib layout.
        local checkout = root
        if not os.isfile(path.join(checkout, "Cargo.toml")) then
            checkout = path.join(root, "third_party", "docling.rs")
        end
        local ffi_inc, libfile, cargo_dir
        local static_link = config.get("docling_static") == true
        if os.isfile(path.join(checkout, "Cargo.toml")) then
            ffi_inc  = path.join(checkout, "crates", "docling-ffi", "include")
            libfile  = path.join(checkout, "target", "release", static_link and "libdocling_ffi.a" or "libdocling_ffi.so")
            cargo_dir = checkout
        else
            ffi_inc  = path.join(root, "include")
            libfile  = path.join(root, "lib", static_link and "libdocling_ffi.a" or "libdocling_ffi.so")
        end

        local header = path.join(ffi_inc, "docling.h")
        if not os.isfile(header) then
            raise("docling_ffi: docling.h not found at " .. header
                .. "\n  expected a docling-cpp checkout or an installed layout "
                .. "(<root>/include/docling.h).")
        end

        -- Build the Rust static library on demand (same command as the CMake
        -- integration: cargo build --release -p docling-ffi).
        if not os.isfile(libfile) then
            if cargo_dir and config.get("docling_build") ~= false then
                local cargo = find_program("cargo")
                if not cargo then
                    raise("docling_ffi: " .. libfile .. " is missing and cargo was not found.\n"
                        .. "  Install Rust (https://rustup.rs) or build it by hand:\n"
                        .. "    cd " .. cargo_dir .. " && cargo build --release -p docling-ffi")
                end
                cprint("${color.build.object}[docling] cargo build --release -p docling-ffi")
                local ok = try {
                    function ()
                        os.execv(cargo, {
                            "build", "--release", "-p", "docling-ffi",
                            "--target-dir", path.join(cargo_dir, "target"),
                        }, {curdir = cargo_dir})
                        return true
                    end
                }
                if not ok or not os.isfile(libfile) then
                    raise("docling_ffi: cargo build failed; expected " .. libfile)
                end
            end
            if not os.isfile(libfile) then
                raise("docling_ffi: " .. libfile .. " is missing.\n"
                    .. "  Build it with: cd " .. (cargo_dir or root)
                    .. " && cargo build --release -p docling-ffi")
            end
        end

        -- Runtime models. Missing models do not fail the build; PDF/OCR
        -- conversion reports the missing file at run time.
        local models = config.get("docling_models_dir")
        if not nonempty(models) then
            local home = os.getenv("HOME")
            models = home and path.join(home, ".local", "share", "sgrn", "docling", "models")
                or path.join(root, ".models")
        end
        if not os.isfile(path.join(models, "layout_heron.onnx")) then
            local script = path.join(checkout, "scripts", "install", "download_dependencies.sh")
            if config.get("docling_download_models") and os.isfile(script) then
                cprint("${color.build.object}[docling] downloading ONNX models into " .. models)
                os.mkdir(models)
                os.execv("sh", {script}, {curdir = root})
                -- The upstream script intentionally writes `.models/` below
                -- its working directory. Relocate that directory into the
                -- deployment-owned SGRN data path used at runtime.
                if os.isdir(path.join(root, ".models")) and path.absolute(path.join(root, ".models")) ~= path.absolute(models) then
                    os.mkdir(models)
                    os.cp(path.join(root, ".models", "*"), models)
                end
            else
                cprint("${color.warning}[docling] ONNX models not found under %s "
                    .. "(PDF/OCR conversion needs them; enable --docling_download_models=y "
                    .. "or run the upstream download_dependencies.sh)", models)
            end
        end

        return {
            includedirs = {ffi_inc},
            linkdirs    = {path.directory(libfile)},
            -- Link the archive by absolute filename.  The Rust crate also
            -- emits libdocling_ffi.so; using `-ldocling_ffi` would make the
            -- supposedly static SGRN binary depend on that shared object.
            linkflags   = {libfile},
            -- A Rust staticlib is not self-contained: these are the libraries
            -- its std/backtrace/unwind glue expects (same set as the CMake
            -- integration's `target_link_libraries`).
            syslinks    = {"pthread", "dl", "m", "rt", "util", "gcc_s", "stdc++"},
        }
    end)
