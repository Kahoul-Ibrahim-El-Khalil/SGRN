#include <sgrn/utils/spawn.hpp>

#include <cstdio>

int main() {
    using sgrn::utils::runTool;
    int failures = 0;
    const auto check = [&](bool t_ok, const char* t_what) {
        if (!t_ok) {
            std::fprintf(stderr, "FAIL: %s\n", t_what);
            ++failures;
        }
    };
    check(runTool({}) == -1, "empty command");
    check(runTool({"true"}) == 0, "success");
    check(runTool({"false"}) == 1, "exit code");
    check(runTool({"sgrn-no-such-tool"}) != 0, "missing tool");
    check(runTool({"test", "a path/with 'quote'; false", "=", "a path/with 'quote'; false"}) == 0, "argument kept verbatim");
    check(runTool({"sh", "-c", "test \"$PGPASSWORD\" = \"a'b c\""}, "a'b c") == 0, "password with quote");
    return failures == 0 ? 0 : 1;
}
