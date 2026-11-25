#pragma once

// sgrn::docling — C++ glue over the docling.rs C ABI (`docling.h`).
//
// The Rust side is reached through four calls: convert, read the output,
// read the error, free — plus `docling_convert_with_progress` and a version
// probe. This header owns the result handle (RAII), builds the single JSON
// options object the C API expects, and exposes the output as text or bytes.
//
// Naming conventions (shared with the rest of sgrn/lib):
//   * Types and classes : PascalCase  (DocumentConverter, ConvertOptions)
//   * Functions         : camelCase / snake_case as the surrounding file uses
//   * Member variables  : snake_case with trailing underscore (options_)
//   * Function parameters: plain values t_snake_case, pointers tp_snake_case
//
// The storage index only needs "bytes in -> text out"; the richer options
// below are the full docling.rs surface, kept so the CLI/dashboard can pass
// through any of it without a second binding.

#include <charconv>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

struct DoclingResult; // opaque handle from <docling.h>

namespace docling
{

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

enum class DoclingStatus {
    IoError,
    InvalidArgument,
    ConversionError,
    InvalidOutput,
    Unknown,
};

struct DoclingError {
    DoclingStatus status = DoclingStatus::Unknown;
    std::string message;
};

// ---------------------------------------------------------------------------
// Enumerations — the wire values mirror docling.rs's ConvertOptions
// ---------------------------------------------------------------------------

enum class OutputFormat {
    Markdown,
    Json,
    Text,
    Dclx,
    Latex,
    Html,
    Pandoc,
    Vtt,
};

enum class ImageMode {
    Placeholder,
    Embedded,
};

enum class ImageSources {
    None,
    Embedded,
    Local,
    Remote,
};

enum class IpynbOutputs {
    None,
    Text,
};

enum class MetadataOutput {
    None,
    Json,
    Frontmatter,
};

enum class TrackChanges {
    Accept,
    Reject,
    All,
};

enum class ExtractDiagrams {
    Mermaid,
    None,
};

enum class OcrEngine {
    Ppocr,
    Tesseract,
};

enum class OcrMode {
    Default,
    FullPage,
    LayoutRegions,
    PdfAwareLayoutRegions,
};

enum class PictureDescriptionMode {
    Caption,
    Ocr,
};

enum class RedactImages {
    Drop,
    BoxOut,
    Keep,
};

enum class Pipeline {
    Standard,
    Vlm,
};

// wire form: bool or the string "auto"
enum class TextLayerOnly {
    Off,
    On,
    Auto,
};

// ---------------------------------------------------------------------------
// toString — wire spelling the C API expects
// ---------------------------------------------------------------------------

constexpr std::string_view toString(DoclingStatus t_status) noexcept {
    switch (t_status) {
        case DoclingStatus::IoError:
            return "IoError";
        case DoclingStatus::InvalidArgument:
            return "InvalidArgument";
        case DoclingStatus::ConversionError:
            return "ConversionError";
        case DoclingStatus::InvalidOutput:
            return "InvalidOutput";
        case DoclingStatus::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

constexpr std::string_view toString(OutputFormat t_value) noexcept {
    switch (t_value) {
        case OutputFormat::Markdown:
            return "md";
        case OutputFormat::Json:
            return "json";
        case OutputFormat::Text:
            return "text";
        case OutputFormat::Dclx:
            return "dclx";
        case OutputFormat::Latex:
            return "latex";
        case OutputFormat::Html:
            return "html";
        case OutputFormat::Pandoc:
            return "pandoc";
        case OutputFormat::Vtt:
            return "vtt";
    }
    return {};
}

constexpr std::string_view toString(ImageMode t_value) noexcept {
    switch (t_value) {
        case ImageMode::Placeholder:
            return "placeholder";
        case ImageMode::Embedded:
            return "embedded";
    }
    return {};
}

constexpr std::string_view toString(ImageSources t_value) noexcept {
    switch (t_value) {
        case ImageSources::None:
            return "none";
        case ImageSources::Embedded:
            return "embedded";
        case ImageSources::Local:
            return "local";
        case ImageSources::Remote:
            return "remote";
    }
    return {};
}

constexpr std::string_view toString(IpynbOutputs t_value) noexcept {
    switch (t_value) {
        case IpynbOutputs::None:
            return "none";
        case IpynbOutputs::Text:
            return "text";
    }
    return {};
}

constexpr std::string_view toString(MetadataOutput t_value) noexcept {
    switch (t_value) {
        case MetadataOutput::None:
            return "none";
        case MetadataOutput::Json:
            return "json";
        case MetadataOutput::Frontmatter:
            return "frontmatter";
    }
    return {};
}

constexpr std::string_view toString(TrackChanges t_value) noexcept {
    switch (t_value) {
        case TrackChanges::Accept:
            return "accept";
        case TrackChanges::Reject:
            return "reject";
        case TrackChanges::All:
            return "all";
    }
    return {};
}

constexpr std::string_view toString(ExtractDiagrams t_value) noexcept {
    switch (t_value) {
        case ExtractDiagrams::Mermaid:
            return "mermaid";
        case ExtractDiagrams::None:
            return "none";
    }
    return {};
}

constexpr std::string_view toString(OcrEngine t_value) noexcept {
    switch (t_value) {
        case OcrEngine::Ppocr:
            return "ppocr";
        case OcrEngine::Tesseract:
            return "tesseract";
    }
    return {};
}

constexpr std::string_view toString(OcrMode t_value) noexcept {
    switch (t_value) {
        case OcrMode::Default:
            return "default";
        case OcrMode::FullPage:
            return "full_page";
        case OcrMode::LayoutRegions:
            return "layout_regions";
        case OcrMode::PdfAwareLayoutRegions:
            return "pdf_aware_layout_regions";
    }
    return {};
}

constexpr std::string_view toString(PictureDescriptionMode t_value) noexcept {
    switch (t_value) {
        case PictureDescriptionMode::Caption:
            return "caption";
        case PictureDescriptionMode::Ocr:
            return "ocr";
    }
    return {};
}

constexpr std::string_view toString(RedactImages t_value) noexcept {
    switch (t_value) {
        case RedactImages::Drop:
            return "drop";
        case RedactImages::BoxOut:
            return "box_out";
        case RedactImages::Keep:
            return "keep";
    }
    return {};
}

constexpr std::string_view toString(Pipeline t_value) noexcept {
    switch (t_value) {
        case Pipeline::Standard:
            return "standard";
        case Pipeline::Vlm:
            return "vlm";
    }
    return {};
}

constexpr std::string_view toString(TextLayerOnly t_value) noexcept {
    switch (t_value) {
        case TextLayerOnly::Off:
            return "false";
        case TextLayerOnly::On:
            return "true";
        case TextLayerOnly::Auto:
            return "auto";
    }
    return {};
}

// ---------------------------------------------------------------------------
// Values whose wire form is not a plain enum string
// ---------------------------------------------------------------------------

class VideoFrames {
public:
    constexpr VideoFrames() noexcept = default;
    explicit constexpr VideoFrames(std::size_t t_count) noexcept
        : count_(t_count) {
    }

    [[nodiscard]] static constexpr VideoFrames all() noexcept {
        VideoFrames value;
        value.all_ = true;
        value.count_ = 0;
        return value;
    }

    [[nodiscard]] constexpr bool isAll() const noexcept {
        return all_;
    }
    [[nodiscard]] constexpr std::size_t count() const noexcept {
        return count_;
    }

    std::size_t count_ = 0;
    bool all_ = false;
};

inline std::string toString(const VideoFrames& t_value) {
    return t_value.isAll() ? std::string{"all"} : std::to_string(t_value.count());
}

class PdfWordGap {
public:
    enum class Mode {
        Adaptive,
        Legacy,
    };

    PdfWordGap() noexcept = default;
    explicit PdfWordGap(Mode t_mode) noexcept
        : mode_(t_mode) {
    }

    static PdfWordGap adaptive() noexcept {
        return PdfWordGap{Mode::Adaptive};
    }
    static PdfWordGap legacy() noexcept {
        return PdfWordGap{Mode::Legacy};
    }
    static PdfWordGap factor(double t_value) noexcept {
        PdfWordGap gap;
        gap.numeric_ = true;
        gap.factor_ = t_value;
        return gap;
    }

    bool isNumeric() const noexcept {
        return numeric_;
    }
    Mode mode() const noexcept {
        return mode_;
    }

    bool numeric_ = false;
    double factor_ = 0.0;
    Mode mode_ = Mode::Adaptive;
};

inline std::string toString(const PdfWordGap& t_value) {
    if (t_value.isNumeric()) {
        return std::to_string(t_value.factor_);
    }
    return t_value.mode_ == PdfWordGap::Mode::Legacy ? std::string{"legacy"} : std::string{"adaptive"};
}

class RedactMode {
public:
    enum class Kind {
        Label,
        Pseudonym,
        Fixed,
    };

    RedactMode() = default;
    RedactMode(Kind t_kind, std::string t_text)
        : kind_(t_kind)
        , text_(std::move(t_text)) {
    }

    static RedactMode label() {
        return RedactMode{Kind::Label, {}};
    }
    static RedactMode pseudonym() {
        return RedactMode{Kind::Pseudonym, {}};
    }
    static RedactMode fixed(std::string t_text) {
        return RedactMode{Kind::Fixed, std::move(t_text)};
    }

    Kind kind() const noexcept {
        return kind_;
    }
    const std::string& text() const noexcept {
        return text_;
    }

    Kind kind_ = Kind::Label;
    std::string text_;
};

inline std::string toString(const RedactMode& t_value) {
    switch (t_value.kind_) {
        case RedactMode::Kind::Label:
            return "label";
        case RedactMode::Kind::Pseudonym:
            return "pseudonym";
        case RedactMode::Kind::Fixed:
            return "fixed:" + t_value.text_;
    }
    return "label";
}

// ---------------------------------------------------------------------------
// JSON serialization (the C API takes one JSON object)
//
// Every append_json_value writes a *complete* JSON value: strings are quoted,
// numbers and booleans are bare, enums are quoted wire strings. The option
// writer below only emits `"key":` and then calls into this set — it must not
// pre-open a quote (an earlier version did, and every non-string option
// produced invalid JSON).
// ---------------------------------------------------------------------------

namespace detail
{

inline void append_json_string(std::string& out, std::string_view value) {
    static constexpr char hex[] = "0123456789abcdef";
    out += '"';
    for (const unsigned char c : value) {
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out += hex[(c >> 4) & 0xF];
                    out += hex[c & 0xF];
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += '"';
}

inline void append_json_value(std::string& out, bool value) {
    out += value ? "true" : "false";
}

inline void append_json_value(std::string& out, std::string_view value) {
    append_json_string(out, value);
}

inline void append_json_value(std::string& out, const std::string& value) {
    append_json_string(out, value);
}

inline void append_json_value(std::string& out, const char* value) {
    append_json_string(out, value);
}

template <typename T>
    requires std::integral<T>
inline void append_json_value(std::string& out, T value) {
    char buffer[32];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (result.ec == std::errc{}) {
        out.append(buffer, result.ptr);
    }
}

template <typename T>
    requires std::floating_point<T>
inline void append_json_value(std::string& out, T value) {
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general);
    if (result.ec == std::errc{}) {
        out.append(buffer, result.ptr);
    }
}

inline void append_json_value(std::string& out, const std::vector<std::string>& values) {
    out += '[';
    bool first = true;
    for (const auto& value : values) {
        if (!first)
            out += ',';
        first = false;
        append_json_string(out, value);
    }
    out += ']';
}

inline void append_json_value(std::string& out, TextLayerOnly value) {
    switch (value) {
        case TextLayerOnly::Off:
            out += "false";
            break;
        case TextLayerOnly::On:
            out += "true";
            break;
        case TextLayerOnly::Auto:
            out += "\"auto\"";
            break;
    }
}

inline void append_json_value(std::string& out, const VideoFrames& value) {
    if (value.isAll()) {
        out += "\"all\"";
    } else {
        out += std::to_string(value.count());
    }
}

inline void append_json_value(std::string& out, const PdfWordGap& value) {
    if (value.isNumeric()) {
        out += std::to_string(value.factor_);
    } else {
        out += value.mode_ == PdfWordGap::Mode::Legacy ? "\"legacy\"" : "\"adaptive\"";
    }
}

inline void append_json_value(std::string& out, const RedactMode& value) {
    append_json_string(out, toString(value));
}

// Enum serialization — the wire form is a quoted string.
template <typename Enum>
    requires std::is_enum_v<Enum>
inline void append_json_value(std::string& out, Enum value) {
    append_json_string(out, toString(value));
}

} // namespace detail

// ---------------------------------------------------------------------------
// ConvertOptions — one field per docling.rs ConvertOptions key
// ---------------------------------------------------------------------------

#define DOCLING_CONVERT_OPTION_FIELDS(X)                                                                                                   \
    X(to, OutputFormat)                                                                                                                    \
    X(images, ImageMode)                                                                                                                   \
    X(strict, bool)                                                                                                                        \
    X(compact_tables, bool)                                                                                                                \
    X(picture_alt_text, bool)                                                                                                              \
    X(page_break_placeholder, std::string)                                                                                                 \
    X(fetch_images, bool)                                                                                                                  \
    X(image_sources, ImageSources)                                                                                                         \
    X(image_hosts, std::vector<std::string>)                                                                                               \
    X(max_image_bytes, std::uint64_t)                                                                                                      \
    X(max_images, std::size_t)                                                                                                             \
    X(max_image_total_mb, std::uint64_t)                                                                                                   \
    X(min_image_bytes, std::uint64_t)                                                                                                      \
    X(list_attachments, bool)                                                                                                              \
    X(skip_empty_cells, bool)                                                                                                              \
    X(ebcdic_layout, std::string)                                                                                                          \
    X(encoding, std::string)                                                                                                               \
    X(ipynb_outputs, IpynbOutputs)                                                                                                         \
    X(metadata, MetadataOutput)                                                                                                            \
    X(track_changes, TrackChanges)                                                                                                         \
    X(extract_diagrams, ExtractDiagrams)                                                                                                   \
    X(use_outline_level_for_headings, bool)                                                                                                \
    X(use_web_browser, bool)                                                                                                               \
    X(xbrl_taxonomy, std::string)                                                                                                          \
    X(asr_model, std::string)                                                                                                              \
    X(asr_lang, std::string)                                                                                                               \
    X(video_frames, VideoFrames)                                                                                                           \
    X(video_scene_threshold, float)                                                                                                        \
    X(video_frame_max_side, std::uint32_t)                                                                                                 \
    X(video_frame_dedupe, std::uint32_t)                                                                                                   \
    X(pages, std::string)                                                                                                                  \
    X(document_timeout, double)                                                                                                            \
    X(text_layer_only, TextLayerOnly)                                                                                                      \
    X(no_ocr, bool)                                                                                                                        \
    X(skip_ocr, bool)                                                                                                                      \
    X(password, std::string)                                                                                                               \
    X(force_full_page_ocr, bool)                                                                                                           \
    X(replace_broken_text_layer, bool)                                                                                                     \
    X(no_table_former, bool)                                                                                                               \
    X(no_text_panels, bool)                                                                                                                \
    X(heading_hierarchy, bool)                                                                                                             \
    X(script_positions, bool)                                                                                                              \
    X(ocr_engine, OcrEngine)                                                                                                               \
    X(ocr_lang, std::string)                                                                                                               \
    X(ocr_mode, OcrMode)                                                                                                                   \
    X(ocr_scale, float)                                                                                                                    \
    X(pdf_word_gap, PdfWordGap)                                                                                                            \
    X(pdf_keep_typography, bool)                                                                                                           \
    X(pdf_report_repairs, bool)                                                                                                            \
    X(ocr_textline_orientation, bool)                                                                                                      \
    X(images_scale, float)                                                                                                                 \
    X(page_images, bool)                                                                                                                   \
    X(use_embedded_picture_images, bool)                                                                                                   \
    X(do_picture_classification, bool)                                                                                                     \
    X(do_code_enrichment, bool)                                                                                                            \
    X(do_formula_enrichment, bool)                                                                                                         \
    X(do_picture_ocr, bool)                                                                                                                \
    X(picture_ocr_classes, std::string)                                                                                                    \
    X(picture_ocr_min_side, std::uint32_t)                                                                                                 \
    X(picture_ocr_scale, float)                                                                                                            \
    X(keep_picture_images, bool)                                                                                                           \
    X(do_picture_description, bool)                                                                                                        \
    X(picture_description_endpoint, std::string)                                                                                           \
    X(picture_description_model, std::string)                                                                                              \
    X(picture_description_api_key, std::string)                                                                                            \
    X(picture_description_prompt, std::string)                                                                                             \
    X(picture_description_mode, PictureDescriptionMode)                                                                                    \
    X(picture_description_concurrency, std::size_t)                                                                                        \
    X(redact_pii, bool)                                                                                                                    \
    X(redact_mode, RedactMode)                                                                                                             \
    X(redact_kinds, std::string)                                                                                                           \
    X(redact_pattern, std::string)                                                                                                         \
    X(redact_images, RedactImages)                                                                                                         \
    X(redact_allow_terms, std::string)                                                                                                     \
    X(redact_deny_terms, std::string)                                                                                                      \
    X(redact_allow_patterns, std::string)                                                                                                  \
    X(redact_ner_min_score, float)                                                                                                         \
    X(pipeline, Pipeline)                                                                                                                  \
    X(vlm_endpoint, std::string)                                                                                                           \
    X(vlm_model, std::string)                                                                                                              \
    X(vlm_api_key, std::string)                                                                                                            \
    X(vlm_prompt, std::string)                                                                                                             \
    X(vlm_max_tokens, std::size_t)

struct ConvertOptions {
#define DOCLING_DECLARE_OPTION(name, type) std::optional<type> name;
    DOCLING_CONVERT_OPTION_FIELDS(DOCLING_DECLARE_OPTION)
#undef DOCLING_DECLARE_OPTION

    [[nodiscard]] std::string to_json() const {
        std::string out;
        out += '{';
        bool first = true;
        auto separator = [&] {
            if (!first) {
                out += ',';
            }
            first = false;
        };

#define DOCLING_SERIALIZE_OPTION(name, type)                                                                                               \
    if (name.has_value()) {                                                                                                                \
        separator();                                                                                                                       \
        out += '"';                                                                                                                        \
        out += #name;                                                                                                                      \
        out += "\":";                                                                                                                      \
        detail::append_json_value(out, *name);                                                                                             \
    }
        DOCLING_CONVERT_OPTION_FIELDS(DOCLING_SERIALIZE_OPTION)
#undef DOCLING_SERIALIZE_OPTION

        out += '}';
        return out;
    }

    [[nodiscard]] static std::vector<std::string_view> field_names() {
        return {
#define DOCLING_NAME_OPTION(name, type) std::string_view{#name},
            DOCLING_CONVERT_OPTION_FIELDS(DOCLING_NAME_OPTION)
#undef DOCLING_NAME_OPTION
        };
    }
};

#undef DOCLING_CONVERT_OPTION_FIELDS

namespace asr_model
{
inline constexpr std::string_view kWhisperTinyEn = "whisper_tiny_en";
inline constexpr std::string_view kWhisperBaseEn = "whisper_base_en";
inline constexpr std::string_view kWhisperSmallEn = "whisper_small_en";
inline constexpr std::string_view kWhisperDistilSmallEn = "whisper_distil_small_en";
inline constexpr std::string_view kParakeetTdt06bV3 = "parakeet_tdt_0.6b_v3";
} // namespace asr_model

// ---------------------------------------------------------------------------
// Document — RAII owner of a conversion result
// ---------------------------------------------------------------------------

class Document {
public:
    Document() = default;
    Document(Document&& t_other) noexcept;
    Document& operator=(Document&& t_other) noexcept;
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;
    ~Document();

    [[nodiscard]] bool valid() const noexcept {
        return result_ != nullptr;
    }
    explicit operator bool() const noexcept {
        return valid();
    }

    [[nodiscard]] std::string_view text() const noexcept;
    [[nodiscard]] std::span<const std::uint8_t> bytes() const noexcept;
    [[nodiscard]] std::string str() const {
        return std::string(text());
    }
    [[nodiscard]] bool isBinary() const noexcept {
        return binary_;
    }

private:
    friend class DocumentConverter;

    Document(DoclingResult* tp_result, bool t_binary) noexcept
        : result_(tp_result)
        , binary_(t_binary) {
    }
    DoclingResult* result_ = nullptr;
    bool binary_ = false;
};

using ConversionResult = std::expected<Document, DoclingError>;

using ProgressCallback = std::function<void(std::string_view event_json)>;

// ---------------------------------------------------------------------------
// DocumentConverter — configuration + conversion entry points
// ---------------------------------------------------------------------------

class DocumentConverter {
public:
    DocumentConverter() = default;
    explicit DocumentConverter(ConvertOptions t_options)
        : options_(std::move(t_options)) {
    }

    [[nodiscard]] const ConvertOptions& options() const noexcept {
        return options_;
    }
    [[nodiscard]] ConvertOptions& options() noexcept {
        return options_;
    }
    void setOptions(ConvertOptions t_options) {
        options_ = std::move(t_options);
    }

    // Conversion entry points — definitions in document-converter.cpp
    ConversionResult convert(const std::filesystem::path& t_input) const;
    ConversionResult convert(const std::filesystem::path& t_input, const ConvertOptions& t_options) const;
    ConversionResult convert(std::span<const std::uint8_t> t_bytes, std::string_view t_filename) const;
    ConversionResult convert(std::span<const std::uint8_t> t_bytes, std::string_view t_filename, const ConvertOptions& t_options) const;
    ConversionResult convert(std::span<const std::uint8_t> t_bytes, std::string_view t_filename, const ConvertOptions& t_options,
        ProgressCallback t_callback) const;

    ConversionResult to_markdown(const std::filesystem::path& t_input) const;
    ConversionResult to_json(const std::filesystem::path& t_input) const;

private:
    ConvertOptions options_;
};

// ---------------------------------------------------------------------------
// Free functions (definitions in document-converter.cpp)
// ---------------------------------------------------------------------------

std::optional<std::string> extract_text(const std::filesystem::path& t_input, const ConvertOptions& t_options);

std::optional<std::string> extract_text(
    std::span<const std::uint8_t> t_bytes, std::string_view t_filename, const ConvertOptions& t_options);

// The linked docling.rs version (C API `docling_version`). Never empty.
std::string_view version() noexcept;

} // namespace docling
