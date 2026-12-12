-- Drop compiler-default include roots from package includedirs. Passing
-- /usr/include as -isystem shadows libstdc++'s include directory and breaks
-- <cmath>'s `#include_next <math.h>` (see the policy comment in xmake.lua).
local function _without_system_incdirs(dirs)
    local kept = {}
    for _, dir in ipairs(dirs or {}) do
        if path.normalize(dir) ~= "/usr/include" then
            table.insert(kept, dir)
        end
    end
    return kept
end

package("drogon")
    set_homepage("https://drogon.org")
    set_description("C++14/17/20 based HTTP Web Framework (static)")
    set_license("MIT")

    -- Use the full 40-char commit SHA for v1.9.14 instead of a tag name so
    -- xmake performs a checkout + full `git submodule update --init --recursive`
    -- rather than `--depth 1 --shallow-submodules` (which drops trantor in CI).
    add_urls("https://github.com/drogonframework/drogon.git", {submodules = true})
    add_versions("1.9.14", "3aae769cc405cf5abb9d477675c6430924f02c7c")

    add_deps("cmake")
    -- libpq is sourced from xmake-repo (built from source → libpq.a + libpgcommon.a + libpgport.a)
    add_deps("jsoncpp", "openssl", "zlib", "c-ares", "libpq", "libuuid")
    -- order matters for static linking: drogon depends on trantor, so trantor must come after
    add_links("drogon", "trantor")
    add_syslinks("pthread", "dl")

    -- Native Linux only: `xmake/packages.lua` selects {system = true} when the
    -- installed Drogon is >= 1.9.11 (the minimum API level SGRN uses). Cross
    -- builds (mingw/windows/arm64) and older distro packages do not pass
    -- {system = true}, so they fall through to on_install and build the
    -- target-arch static libraries below.
    on_fetch("linux", function (package, opt)
        if not opt.system then return end
        import("lib.detect.find_package")

        -- 1) pkg-config, when the distro ships drogon.pc
        local pkg = find_package("pkgconfig::drogon")
        if pkg and pkg.includedirs and pkg.linkdirs then
            return {
                includedirs = _without_system_incdirs(pkg.includedirs),
                linkdirs    = pkg.linkdirs,
                links       = {"drogon", "trantor"},
                syslinks    = {"pthread", "dl"},
                rpathdirs   = pkg.linkdirs,
            }
        end

        -- 2) Manual prefix scan (Debian/Ubuntu multiarch + /usr/local installs).
        for _, prefix in ipairs({"/usr/local", "/usr"}) do
            local incdir = path.join(prefix, "include")
            if os.isfile(path.join(incdir, "drogon", "drogon.h")) then
                local libdirs = {
                    path.join(prefix, "lib", "x86_64-linux-gnu"),
                    path.join(prefix, "lib", "aarch64-linux-gnu"),
                    path.join(prefix, "lib64"),
                    path.join(prefix, "lib"),
                }
                for _, libdir in ipairs(libdirs) do
                    local has_drogon = os.isfile(path.join(libdir, "libdrogon.so"))
                                    or os.isfile(path.join(libdir, "libdrogon.a"))
                    local has_trantor = os.isfile(path.join(libdir, "libtrantor.so"))
                                     or os.isfile(path.join(libdir, "libtrantor.a"))
                    if has_drogon and has_trantor then
                        local result = {
                            linkdirs    = {libdir},
                            links       = {"drogon", "trantor"},
                            syslinks    = {"pthread", "dl"},
                            rpathdirs   = {libdir},
                        }
                        local incdirs = _without_system_incdirs({incdir})
                        if #incdirs > 0 then result.includedirs = incdirs end
                        return result
                    end
                end
            end
        end
        -- Not found: xmake will report that the system package is missing.
    end)

    on_install(function (package)
        -- Self-heal if a cached/shallow checkout missed the trantor submodule.
        if not os.isfile("trantor/CMakeLists.txt") and os.isdir(".git") then
            os.execv("git", {"submodule", "sync", "--recursive"})
            os.execv("git", {"submodule", "update", "--init", "--recursive"})
        end
        assert(os.isfile("trantor/CMakeLists.txt"), "[drogon] trantor submodule missing (incomplete clone)")

        local configs = {
            "-DBUILD_TESTING=OFF",
            "-DBUILD_EXAMPLES=OFF",
            "-DBUILD_DOC=OFF",
            "-DBUILD_REDIS=OFF",
            "-DBUILD_CTL=OFF",
            "-DBUILD_ORM=ON",
            "-DBUILD_POSTGRESQL=ON",
            "-DBUILD_SQLITE=OFF",
            "-DBUILD_BROTLI=OFF",
            "-DBUILD_SHARED_LIBS=OFF",
            "-DLIBPQ_BATCH_MODE=OFF",
            "-DCMAKE_POSITION_INDEPENDENT_CODE=ON"
        }
        if package:is_plat("linux") and not package:is_cross() then
            if os.isfile("/usr/bin/gcc") and os.isfile("/usr/bin/g++") then
                table.insert(configs, "-DCMAKE_C_COMPILER=/usr/bin/gcc")
                table.insert(configs, "-DCMAKE_CXX_COMPILER=/usr/bin/g++")
            end
        end

        local dep_jsoncpp = package:dep("jsoncpp")
        if dep_jsoncpp and not dep_jsoncpp:is_system() and dep_jsoncpp:installdir() then
            local jc_inst = dep_jsoncpp:installdir()
            local jc_inc = path.join(jc_inst, "include")
            table.insert(configs, "-DCMAKE_DISABLE_FIND_PACKAGE_jsoncpp=ON")
            table.insert(configs, "-DJSONCPP_INCLUDE_DIRS=" .. jc_inc)
            table.insert(configs, "-DJsoncpp_INCLUDE_DIR=" .. jc_inc)
            for _, cand in ipairs({
                path.join(jc_inst, "lib", "libjsoncpp.a"),
                path.join(jc_inst, "lib64", "libjsoncpp.a"),
                path.join(jc_inst, "lib", "libjsoncpp.so"),
                path.join(jc_inst, "lib64", "libjsoncpp.so"),
            }) do
                if os.isfile(cand) then
                    table.insert(configs, "-DJSONCPP_LIBRARIES=" .. cand)
                    break
                end
            end
        elseif os.isdir("/usr/include/jsoncpp") then
            table.insert(configs, "-DJSONCPP_INCLUDE_DIRS=/usr/include/jsoncpp")
            table.insert(configs, "-DJsoncpp_INCLUDE_DIR=/usr/include/jsoncpp")
        end

        -- Pass libpq paths: check dep installdir first, then fall back to system
        local pg_inc = nil
        local pg_lib = nil
        local dep_pq = package:dep("libpq")
        if dep_pq and dep_pq:installdir() then
            local pq_inst = dep_pq:installdir()
            local cand_inc = path.join(pq_inst, "include")
            local cand_a   = path.join(pq_inst, "lib", "libpq.a")
            local cand_so  = path.join(pq_inst, "lib", "libpq.so")
            if os.isdir(cand_inc) then pg_inc = cand_inc end
            if os.isfile(cand_a) then pg_lib = cand_a
            elseif os.isfile(cand_so) then pg_lib = cand_so end
        end

        if not pg_inc or not pg_lib then
            for _, dir in ipairs({"/usr/include/postgresql", "/usr/local/include/postgresql", "/usr/include"}) do
                if os.isfile(path.join(dir, "libpq-fe.h")) then
                    pg_inc = dir
                    break
                end
            end
            for _, f in ipairs({
                "/usr/lib/x86_64-linux-gnu/libpq.so",
                "/usr/lib64/libpq.so",
                "/usr/lib/libpq.so",
                "/usr/lib/x86_64-linux-gnu/libpq.a",
                "/usr/lib64/libpq.a",
                "/usr/lib/libpq.a",
            }) do
                if os.isfile(f) then
                    pg_lib = f
                    break
                end
            end
        end

        if pg_inc then
            table.insert(configs, "-DPostgreSQL_INCLUDE_DIR=" .. pg_inc)
            table.insert(configs, "-DPG_INCLUDE_DIR=" .. pg_inc)
        end
        if pg_lib then
            table.insert(configs, "-DPostgreSQL_LIBRARY=" .. pg_lib)
            table.insert(configs, "-DPostgreSQL_LIBRARIES=" .. pg_lib)
            table.insert(configs, "-DPostgreSQL_LIBRARY_RELEASE=" .. pg_lib)
            table.insert(configs, "-DPostgreSQL_LIBRARY_DEBUG=" .. pg_lib)
            table.insert(configs, "-DPG_LIBRARY=" .. pg_lib)
            table.insert(configs, "-DPG_LIBRARIES=" .. pg_lib)
        end

        import("package.tools.cmake").install(package, configs)

        -- trantor is built from drogon's submodule; make sure its library ends up in lib/
        local libdir = package:installdir("lib")
        os.mkdir(libdir)
        if not os.isfile(path.join(libdir, "libtrantor.a")) then
            local found = os.files(path.join(package:buildir(), "**", "libtrantor.a"))
            assert(found and #found > 0, "[drogon] libtrantor.a was not built")
            os.cp(found[1], libdir)
        end
    end)

    -- Skipping on_test: linking libdrogon.a needs all transitive pg deps;
    -- a successful on_install is sufficient.
