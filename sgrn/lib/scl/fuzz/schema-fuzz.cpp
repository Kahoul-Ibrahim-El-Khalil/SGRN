// libFuzzer harness: schema JSON loading and SCL source parsing.
// Run with sgrn/lib/scl/fuzz/run.sh
#include <sgrn/scl/schema/DbSymbolsParser.hpp>
#include <sgrn/scl/schema/SchemaSerializer.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <unistd.h>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* t_data, size_t t_size) {
    const std::string_view text(reinterpret_cast<const char*>(t_data), t_size);
    (void)sgrn::scl::SchemaSerializer::parseContent(text, true);

    static const std::string path = "/tmp/sgrn-fuzz-" + std::to_string(::getpid()) + ".scl";
    if (std::FILE* file = std::fopen(path.c_str(), "wb")) {
        std::fwrite(t_data, 1, t_size, file);
        std::fclose(file);
        (void)sgrn::scl::DbSymbolsParser::parseCollection({path});
    }
    return 0;
}
