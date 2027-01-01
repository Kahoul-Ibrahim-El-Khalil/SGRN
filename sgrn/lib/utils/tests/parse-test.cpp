#include <sgrn/utils/parse.hpp>

#include <cstdint>
#include <cstdio>

int main() {
    using sgrn::utils::parseInt;
    int failures = 0;
    const auto check = [&](bool t_ok, const char* t_what) {
        if (!t_ok) {
            std::fprintf(stderr, "FAIL: %s\n", t_what);
            ++failures;
        }
    };
    check(parseInt<int>("42") == 42, "plain number");
    check(parseInt<int>("-7") == -7, "negative");
    check(!parseInt<int>(""), "empty");
    check(!parseInt<int>("12abc"), "trailing text");
    check(!parseInt<int>(" 1"), "leading space");
    check(!parseInt<uint32_t>("-1"), "negative unsigned");
    check(!parseInt<uint32_t>("4294967296"), "overflow");
    check(!parseInt<uint16_t>("65536"), "uint16 overflow");
    return failures == 0 ? 0 : 1;
}
