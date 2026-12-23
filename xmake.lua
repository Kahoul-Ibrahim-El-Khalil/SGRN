-- SGRN root xmake.lua (replaces the CMake build entirely)
--
--   xmake f -p linux -m release -y && xmake          native static release
--   xmake f -k shared -m debug                       dev build (shared libs, $ORIGIN rpath)
--   xmake f -p mingw -a x86_64 -m release -y && xmake            win64 cross
--   xmake f -p cross -a arm64 --cross=aarch64-linux-gnu- -m release -y && xmake   arm64 cross
--   xmake f --tests=y && xmake test                  tests
-- See xmake/README.md for the full CMake-preset mapping.

set_xmakever("2.8.5")
set_project("SGRN")
set_version("1.0.0")
set_config("buildir", ".build")

add_moduledirs("xmake/modules")

-- Lock in GNU compilers on Linux (prevents Conda/Micromamba MinGW leakage)
if is_plat("linux") then
    set_toolchains("gcc")

    -- Use ccache as the compiler launcher when it is installed.  Keep the
    -- real GCC toolchain visible to xmake by passing it as the wrapped
    -- compiler; this also keeps linking on the normal g++ path.
    local ccache = os.getenv("CCACHE")
    if not ccache or ccache == "" then
        for _, candidate in ipairs({"/usr/bin/ccache", "/usr/local/bin/ccache"}) do
            if os.isfile(candidate) then
                ccache = candidate
                break
            end
        end
    end
    if ccache then
        set_toolset("cc", ccache .. " gcc")
        set_toolset("cxx", ccache .. " g++")
        -- Avoid stacking xmake's object cache on top of ccache.
        set_policy("build.ccache", false)
    else
        set_toolset("cc", "gcc")
        set_toolset("cxx", "g++")
    end
    add_ldflags("-B/usr/bin/", {force = true})
    add_shflags("-B/usr/bin/", {force = true})
    if is_arch("x86_64") then
        add_ldflags("-Wl,-rpath-link,/usr/lib/x86_64-linux-gnu", {force = true})
        add_shflags("-Wl,-rpath-link,/usr/lib/x86_64-linux-gnu", {force = true})
    end
end

-- Never pass package include directories as `-isystem`. Several distro
-- packages (readline, libuuid, drogon, libpq, ...) resolve to the standard
-- `/usr/include` root. `-isystem /usr/include` is searched *before* libstdc++'s
-- own include directory, so `#include_next <math.h>` in <cmath> skips the real
-- math.h and fails with "fatal error: math.h: No such file or directory".
-- Plain `-I` keeps system headers usable while still finding package headers.
set_policy("package.include_external_headers", false)

set_languages("cxx23", "c11")
set_defaultmode("release")
add_rules("mode.release", "mode.debug")
add_rules("plugin.compile_commands.autoupdate", {outputdir = "."})

includes("deps-versions.lua")   -- dependency versions (SGRN_DEPS)
includes("xmake/options.lua")
includes("xmake/rules.lua")
includes("xmake/packages.lua")

-- Unity builds are intentionally disabled: sgrn.base rejects the
-- c[++].unity_build rules because they multiply peak compiler RAM.
add_rules("sgrn.base")

includes("sgrn")
includes("xmake/tasks.lua")
