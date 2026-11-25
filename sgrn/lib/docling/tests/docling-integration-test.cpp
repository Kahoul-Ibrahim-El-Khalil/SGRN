// docling integration tests.
//
// Two layers:
//   1. pure glue — ConvertOptions::to_json() must emit valid JSON (the
//      docling-cpp reference wrapper opened a quote for every value and only
//      closed it for strings, so every non-string option was malformed);
//   2. the real C ABI — version probe plus a declarative VTT conversion that
//      exercises the whole path: options JSON -> Rust converter -> output
//      buffer -> Document::text().
//
// The VTT path needs no ONNX models. A PDF conversion is run only when
// SGRN_DOCLING_TEST_PDF points at a file and the configured models directory
// is present; otherwise it is skipped, not failed.

#include <sgrn/docling/document-converter.hpp>

#include <json/json.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

// Injected by sgrn/lib/xmake.lua; fall back so the test still compiles when
// built by hand.
#ifndef SGRN_TEST_SOURCE_DIR
#define SGRN_TEST_SOURCE_DIR "."
#endif
#ifndef SGRN_DOCLING_MODELS_DIR
#define SGRN_DOCLING_MODELS_DIR ""
#endif

namespace
{

int g_failures = 0;

#define CHECK(cond)                                                                                                                        \
    do {                                                                                                                                   \
        if (!(cond)) {                                                                                                                     \
            ++g_failures;                                                                                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                                    \
        }                                                                                                                                  \
    } while (0)

#define CHECK_EQ(actual, expected)                                                                                                         \
    do {                                                                                                                                   \
        const auto& a_ = (actual);                                                                                                         \
        const auto& e_ = (expected);                                                                                                       \
        if (!(a_ == e_)) {                                                                                                                 \
            ++g_failures;                                                                                                                  \
            std::printf("FAIL %s:%d: %s != %s\n", __FILE__, __LINE__, #actual, #expected);                                                 \
        }                                                                                                                                  \
    } while (0)

Json::Value parse_json(const std::string& t_raw, bool* tp_ok = nullptr) {
    Json::Value value;
    Json::CharReaderBuilder builder;
    std::string errors;
    const std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    const bool ok = reader->parse(t_raw.data(), t_raw.data() + t_raw.size(), &value, &errors);
    if (tp_ok != nullptr) {
        *tp_ok = ok;
    }
    if (!ok && tp_ok == nullptr) {
        std::printf("FAIL: invalid JSON from to_json(): %s\n  raw: %s\n", errors.c_str(), t_raw.c_str());
        ++g_failures;
    }
    return value;
}

void test_version() {
    const std::string_view v = docling::version();
    CHECK(!v.empty());
    CHECK(v.front() >= '0' && v.front() <= '9');
}

void test_options_json() {
    // Defaults serialize to an empty object.
    {
        docling::ConvertOptions options;
        CHECK_EQ(options.to_json(), std::string{"{}"});
    }

    // Every value kind the C API accepts, in one object.
    docling::ConvertOptions options;
    options.to = docling::OutputFormat::Markdown;
    options.strict = true;
    options.pages = "1-2";
    options.text_layer_only = docling::TextLayerOnly::Auto;
    options.video_frames = docling::VideoFrames::all();
    options.redact_mode = docling::RedactMode::fixed("X");
    options.image_hosts = std::vector<std::string>{"example.com", "*.cdn.test"};
    options.max_images = 3;
    options.document_timeout = 1.5;
    options.pipeline = docling::Pipeline::Standard;

    const std::string raw = options.to_json();
    const Json::Value json = parse_json(raw);

    CHECK_EQ(json["to"].asString(), std::string{"md"});
    CHECK(json["strict"].isBool());
    CHECK(json["strict"].asBool());
    CHECK_EQ(json["pages"].asString(), std::string{"1-2"});
    CHECK_EQ(json["text_layer_only"].asString(), std::string{"auto"});
    CHECK_EQ(json["video_frames"].asString(), std::string{"all"});
    CHECK_EQ(json["redact_mode"].asString(), std::string{"fixed:X"});
    CHECK(json["image_hosts"].isArray());
    CHECK_EQ(json["image_hosts"].size(), 2u);
    CHECK_EQ(json["image_hosts"][1].asString(), std::string{"*.cdn.test"});
    CHECK(json["max_images"].isUInt());
    CHECK_EQ(json["max_images"].asUInt(), 3u);
    CHECK(json["document_timeout"].isDouble());
    CHECK_EQ(json["pipeline"].asString(), std::string{"standard"});

    // Booleans must be bare true/false, not quoted strings.
    CHECK(raw.find("\"strict\":true") != std::string::npos);
    // text_layer_only Off/On are bare booleans; Auto is the string "auto".
    docling::ConvertOptions layer;
    layer.text_layer_only = docling::TextLayerOnly::On;
    CHECK_EQ(layer.to_json(), std::string{R"({"text_layer_only":true})"});
    layer.text_layer_only = docling::TextLayerOnly::Off;
    CHECK_EQ(layer.to_json(), std::string{R"({"text_layer_only":false})"});

    // Strings are escaped, not injected.
    docling::ConvertOptions quoted;
    quoted.page_break_placeholder = std::string{"a\"b\\c\n"};
    const Json::Value quoted_json = parse_json(quoted.to_json());
    CHECK_EQ(quoted_json["page_break_placeholder"].asString(), std::string{"a\"b\\c\n"});
}

void test_vtt_conversion() {
    const std::filesystem::path fixture = std::filesystem::path{SGRN_TEST_SOURCE_DIR} / "sgrn/lib/docling/tests/data/sample.vtt";

    docling::ConvertOptions options;
    options.to = docling::OutputFormat::Text;
    docling::DocumentConverter converter(options);

    auto result = converter.convert(fixture);
    CHECK(static_cast<bool>(result));
    if (!result) {
        std::printf("  conversion error: %s\n", result.error().message.c_str());
        return;
    }

    const std::string text = result->str();
    CHECK(!text.empty());
    CHECK(text.find("Hello from docling integration.") != std::string::npos);
    CHECK(text.find("The storage index will read this text.") != std::string::npos);
}

// The options object must survive the FFI's strict parser: an unknown or
// malformed key fails the conversion rather than being ignored.
void test_options_round_trip_through_ffi() {
    const std::filesystem::path fixture = std::filesystem::path{SGRN_TEST_SOURCE_DIR} / "sgrn/lib/docling/tests/data/sample.vtt";

    docling::ConvertOptions options;
    options.to = docling::OutputFormat::Text;
    options.strict = false;
    options.compact_tables = true;
    options.metadata = docling::MetadataOutput::None;
    options.text_layer_only = docling::TextLayerOnly::Off;

    docling::DocumentConverter converter(options);
    auto result = converter.convert(fixture);
    CHECK(static_cast<bool>(result));
    if (result) {
        CHECK(result->str().find("Hello from docling integration.") != std::string::npos);
    }
}

void test_error_paths() {
    docling::ConvertOptions options;
    options.to = docling::OutputFormat::Text;
    docling::DocumentConverter converter(options);

    // Empty filename is rejected before reaching the C ABI.
    const std::uint8_t byte = 0;
    auto empty_name = converter.convert(std::span<const std::uint8_t>(&byte, 1), std::string_view{});
    CHECK(!empty_name);
    if (!empty_name) {
        CHECK(empty_name.error().status == docling::DoclingStatus::InvalidArgument);
    }

    // A missing file surfaces as IoError from the C++ reader.
    auto missing = converter.convert(std::filesystem::path{"/nonexistent/sgrn-docling-probe.pdf"});
    CHECK(!missing);
    if (!missing) {
        CHECK(missing.error().status == docling::DoclingStatus::IoError);
    }
}

// Optional: a real PDF through the ONNX pipeline. Skipped unless the caller
// provides a file and the configured models directory has the layout model.
void test_pdf_conversion_if_available() {
    const char* pdf = std::getenv("SGRN_DOCLING_TEST_PDF");
    if (pdf == nullptr || *pdf == '\0') {
        std::printf("  (skipped PDF conversion: SGRN_DOCLING_TEST_PDF not set)\n");
        return;
    }

    const std::filesystem::path models{SGRN_DOCLING_MODELS_DIR};
    if (models.empty() || !std::filesystem::exists(models / "layout_heron.onnx")) {
        std::printf("  (skipped PDF conversion: models not found under %s)\n", models.string().c_str());
        return;
    }

#if !defined(_WIN32)
    ::setenv("DOCLING_RS_MODELS_DIR", models.c_str(), 0);
#endif

    docling::ConvertOptions options;
    options.to = docling::OutputFormat::Text;
    docling::DocumentConverter converter(options);

    auto result = converter.convert(std::filesystem::path{pdf});
    CHECK(static_cast<bool>(result));
    if (result) {
        CHECK(!result->text().empty());
    } else {
        std::printf("  PDF conversion error: %s\n", result.error().message.c_str());
    }
}

} // namespace

int main() {
    std::printf("docling version: %.*s\n", static_cast<int>(docling::version().size()), docling::version().data());

    test_version();
    test_options_json();
    test_vtt_conversion();
    test_options_round_trip_through_ffi();
    test_error_paths();
    test_pdf_conversion_if_available();

    if (g_failures == 0) {
        std::printf("docling_integration_test: all checks passed\n");
    } else {
        std::printf("docling_integration_test: %d FAILURES\n", g_failures);
    }
    return g_failures == 0 ? 0 : 1;
}
