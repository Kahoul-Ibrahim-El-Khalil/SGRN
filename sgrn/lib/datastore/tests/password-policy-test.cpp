#include <sgrn/datastore/services/password-policy.hpp>

#include <cstdio>

int main() {
    int failures = 0;
    const auto check = [&failures](bool value, const char* expression) {
        if (!value) {
            std::printf("FAIL: %s\n", expression);
            ++failures;
        }
    };
    check(sgrn::datastore::auth::validatePassword("short").has_value(), "short password rejected");
    check(sgrn::datastore::auth::validatePassword("adminroot").has_value(), "known default rejected");
    check(sgrn::datastore::auth::validatePassword("alice@example.test", "Alice@Example.Test").has_value(), "email rejected");
    check(!sgrn::datastore::auth::validatePassword("correct horse battery staple").has_value(), "strong password accepted");
    return failures == 0 ? 0 : 1;
}
