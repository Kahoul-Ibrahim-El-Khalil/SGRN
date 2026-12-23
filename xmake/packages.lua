-- xmake/packages.lua
-- Package recipes (niche libraries) and dependency declarations.
-- Replaces cmake/deps*.cmake, cmake/deps/*.cmake and deps/CMakeLists.txt.

includes("packages/snap7.lua")
includes("packages/angelscript.lua")
includes("packages/opener.lua")
includes("packages/sqlite_modern_cpp.lua")
includes("packages/open62541.lua")
includes("packages/drogon.lua")
includes("packages/libmodbus.lua")
includes("packages/xml_h.lua")
includes("packages/reproc.lua")
includes("packages/sgrn_torch.lua")
includes("packages/sgrn_docling.lua")
includes("packages/libpq.lua")
includes("packages/readline.lua")
includes("packages/ixwebsocket.lua")

-- Versions come from deps-versions.lua ("latest" = no version constraint).
local versions = SGRN_DEPS or {}
local function req(name, extra)
    local v = versions[name]
    local spec = name
    if type(v) == "string" and v ~= "" and v ~= "latest" then
        spec = name .. " " .. v
    end
    add_requires(spec, extra)
end

local static_cfg = {shared = false}
-- Allow prebuilt system C libraries on native Linux (saves compiling OpenSSL,
-- zlib, zstd, sqlite3, c-ares, libuuid from source), but force target-arch
-- static builds from xmake-repo when cross-compiling (mingw/windows/arm64).
local native_linux = is_host("linux") and is_plat("linux") and is_arch(os.arch())
local sys_c_opts = native_linux and {system = true} or {configs = static_cfg, system = false}
local fallback_c_opts = native_linux and nil or {configs = static_cfg, system = false}

-- Drogon 1.9.11 is the minimum distro version SGRN can build against: the
-- vector-bind execSqlCoro overload landed in 1.9.11, and SafeStringMap /
-- ResponseStream / PostgresConfig are 1.9.2-1.9.5 additions. `hasDbClient`
-- (1.9.14) is covered by sgrn/drogon_compat.hpp. Older distro packages therefore
-- build from source instead of producing a broken configuration.
local MIN_SYSTEM_DROGON = "1.9.11"

local function version_at_least(have, want)
    local function parts(s)
        local a, b, c = tostring(s):match("^(%d+)%.(%d+)%.(%d+)")
        return tonumber(a), tonumber(b), tonumber(c)
    end
    local a1, a2, a3 = parts(have)
    local b1, b2, b3 = parts(want)
    if not a1 then return false end
    if a1 ~= b1 then return a1 > b1 end
    if a2 ~= b2 then return a2 > b2 end
    return a3 >= b3
end

local function installed_drogon_version()
    local prefixes = {}
    local root = os.getenv("DROGON_ROOT")
    if root and root ~= "" then table.insert(prefixes, root) end
    table.insert(prefixes, "/usr/local")
    table.insert(prefixes, "/usr")
    for _, prefix in ipairs(prefixes) do
        -- Require the development headers so a runtime-only install can't win.
        if os.isfile(path.join(prefix, "include", "drogon", "drogon.h")) then
            for _, libdir in ipairs({
                path.join(prefix, "lib"),
                path.join(prefix, "lib64"),
                path.join(prefix, "lib", "x86_64-linux-gnu"),
                path.join(prefix, "lib", "aarch64-linux-gnu"),
            }) do
                local matches = os.files(path.join(libdir, "libdrogon.so.*"))
                for _, file in ipairs(matches or {}) do
                    -- e.g. libdrogon.so.1.9.12 -> 1.9.12 (skip the bare SONAME link)
                    local version = file:match("libdrogon%.so%.(%d+%.%d+%.%d+)")
                    if version then return version end
                end
            end
        end
    end
end

local system_drogon_version = native_linux and installed_drogon_version() or nil
local use_system_drogon = system_drogon_version
    and version_at_least(system_drogon_version, MIN_SYSTEM_DROGON)

-- xmake-repo (C++ / header-only: pinned versions & sanitizer-safe)
req("fmt", {configs = static_cfg})
-- jsoncpp crosses Drogon's shared-library boundary (Json::Value appears in
-- Drogon's public API), so when we link the distro libdrogon we must link the
-- distro jsoncpp it was built against. The requirement has to be top-level:
-- xmake does not resolve or expose the dependencies of a system package, so
-- Drogon's add_deps("jsoncpp") contributes no include dirs in that mode.
if has_config("datastore") and use_system_drogon then
    add_requires("jsoncpp", {system = true})
else
    req("jsoncpp", {configs = static_cfg})
end
req("cxxopts", {configs = static_cfg})
req("unordered_dense", {configs = static_cfg})
req("glaze", {configs = static_cfg})
req("crow", {configs = static_cfg})
req("asio")
-- ssl=true defines CPPHTTPLIB_OPENSSL_SUPPORT for every consumer. Keep this
-- global: Client.hpp exposes httplib::Client, whose layout differs with SSL.
req("cpp-httplib", {configs = {shared = false, ssl = true}})
req("ixwebsocket", {configs = static_cfg})

-- xmake-repo (C libraries: prebuilt system packages on native Linux)
req("openssl", sys_c_opts)
req("zlib", sys_c_opts)
req("zstd", fallback_c_opts)
req("sqlite3", sys_c_opts)

-- recipes above
req("libmodbus", {configs = static_cfg})
req("snap7", {configs = static_cfg})
req("angelscript", {configs = static_cfg})
req("opener", {configs = static_cfg})
req("sqlite_modern_cpp", {configs = static_cfg})
req("open62541", {configs = static_cfg})
req("xml_h")
if not is_plat("windows", "mingw") then
    req("readline")
end

if has_config("tests") and not is_plat("mingw", "windows") then
    req("reproc")
end

if has_config("torch") then
    add_requires("sgrn_torch", {system = true})
end

if has_config("docling") then
    add_requires("docling_ffi", {system = true})
end

if has_config("datastore") then
    if native_linux then
        -- Native Linux: link the distro libraries (libdrogon-dev, libpq-dev,
        -- uuid-dev) rather than compiling Drogon/Postgres from source. This keeps
        -- the native build small and lets the package manager ship security
        -- updates. The installed Drogon must be >= 1.9.11 (see
        -- MIN_SYSTEM_DROGON); older distro packages fall back to the source
        -- build below. c-ares stays a source build because distro versions are
        -- older than the release xmake-repo pins. Cross builds use source below.
        if use_system_drogon then
            print(string.format("[sgrn] datastore: using system Drogon %s", system_drogon_version))
            add_requires("drogon", {system = true})
        else
            if system_drogon_version then
                print(string.format("[sgrn] datastore: system Drogon %s is older than %s; building from source",
                    system_drogon_version, MIN_SYSTEM_DROGON))
            else
                print("[sgrn] datastore: no system Drogon found; building from source")
            end
            req("drogon", {configs = static_cfg, system = false})
        end
        add_requires("libpq", {system = true})
        req("c-ares", fallback_c_opts)
        req("libuuid", sys_c_opts)
    else
        -- Cross-compiled targets (mingw/windows/arm64): build target-arch static
        -- libraries from source, since system packages cannot be used in cross mode.
        req("drogon", {configs = static_cfg, system = false})
        req("libpq", {configs = static_cfg, system = false})
        req("c-ares", fallback_c_opts)
        req("libuuid", sys_c_opts)
    end
end
