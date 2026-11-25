#include <sgrn/docling/document-converter.hpp>

#include <docling.h>

#include <cstdint>
#include <expected>
#include <fstream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace docling
{

namespace
{

ConversionResult make_error(DoclingStatus t_status, std::string t_message) {
    return std::unexpected(DoclingError{t_status, std::move(t_message)});
}

std::expected<std::vector<std::uint8_t>, DoclingError> read_file(const std::filesystem::path& t_input) {
    std::ifstream file(t_input, std::ios::binary | std::ios::ate);
    if (!file) {
        return std::unexpected(DoclingError{DoclingStatus::IoError, "Cannot open document: " + t_input.string()});
    }
    std::streamsize size = file.tellg();
    if (size < 0) {
        return std::unexpected(DoclingError{DoclingStatus::IoError, "Cannot determine document size: " + t_input.string()});
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));

    file.seekg(0, std::ios::beg);

    if (!bytes.empty()) {
        file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));

        if (!file || file.gcount() != static_cast<std::streamsize>(bytes.size())) {
            return std::unexpected(DoclingError{DoclingStatus::IoError, "Failed to read complete document: " + t_input.string()});
        }
    }

    return bytes;
}

extern "C" void progress_trampoline(const char* tp_event_json, void* tp_user_data) {
    auto* p_callback = static_cast<ProgressCallback*>(tp_user_data);
    if (p_callback != nullptr && *p_callback) {
        (*p_callback)(std::string_view(tp_event_json));
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Document
// ---------------------------------------------------------------------------

Document::Document(Document&& t_other) noexcept
    : result_(std::exchange(t_other.result_, nullptr))
    , binary_(t_other.binary_) {
    t_other.binary_ = false;
}

Document& Document::operator=(Document&& t_other) noexcept {
    if (this != &t_other) {
        if (result_ != nullptr) {
            docling_result_free(result_);
        }
        result_ = std::exchange(t_other.result_, nullptr);
        binary_ = t_other.binary_;
        t_other.binary_ = false;
    }
    return *this;
}

Document::~Document() {
    if (result_ != nullptr) {
        docling_result_free(result_);
    }
}

std::string_view Document::text() const noexcept {
    if (result_ == nullptr)
        return {};

    const char* p_data = docling_result_output(result_);
    if (p_data == nullptr)
        return {};

    return std::string_view(p_data, static_cast<std::size_t>(docling_result_output_len(result_)));
}

std::span<const std::uint8_t> Document::bytes() const noexcept {
    const auto view = text();
    return std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(view.data()), view.size());
}

// ---------------------------------------------------------------------------
// DocumentConverter
// ---------------------------------------------------------------------------

ConversionResult DocumentConverter::convert(const std::filesystem::path& t_input) const {
    return convert(t_input, options_);
}

ConversionResult DocumentConverter::convert(const std::filesystem::path& t_input, const ConvertOptions& t_options) const {
    auto bytes = read_file(t_input);

    if (!bytes) {
        return std::unexpected(std::move(bytes.error()));
    }

    return convert(std::span<const std::uint8_t>(*bytes), t_input.filename().string(), t_options);
}

ConversionResult DocumentConverter::convert(std::span<const std::uint8_t> t_bytes, std::string_view t_filename) const {
    return convert(t_bytes, t_filename, options_);
}

ConversionResult DocumentConverter::convert(
    std::span<const std::uint8_t> t_bytes, std::string_view t_filename, const ConvertOptions& t_options) const {
    return convert(t_bytes, t_filename, t_options, {});
}

ConversionResult DocumentConverter::convert(std::span<const std::uint8_t> t_bytes, std::string_view t_filename,
    const ConvertOptions& t_options, ProgressCallback t_callback) const {
    if (t_filename.empty()) {
        return make_error(DoclingStatus::InvalidArgument, "A filename with an extension is required");
    }

    if (t_filename.find('\0') != std::string_view::npos) {
        return make_error(DoclingStatus::InvalidArgument, "Filename contains an invalid null character");
    }

    const std::string filename_string(t_filename);
    const std::string options_json = t_options.to_json();

    DoclingResult* p_raw_result = nullptr;

    if (t_callback) {
        p_raw_result = docling_convert_with_progress(t_bytes.data(), static_cast<std::uintptr_t>(t_bytes.size()), filename_string.c_str(),
            options_json.c_str(), &progress_trampoline, &t_callback);
    } else {
        p_raw_result =
            docling_convert(t_bytes.data(), static_cast<std::uintptr_t>(t_bytes.size()), filename_string.c_str(), options_json.c_str());
    }

    if (p_raw_result == nullptr) {
        return make_error(DoclingStatus::ConversionError, "Docling returned a null result");
    }

    const bool binary = t_options.to.has_value() && *t_options.to == OutputFormat::Dclx;
    Document document(p_raw_result, binary);

    if (const char* p_error = docling_result_error(p_raw_result)) {
        return std::unexpected(DoclingError{DoclingStatus::ConversionError, p_error});
    }

    if (docling_result_output(p_raw_result) == nullptr && docling_result_output_len(p_raw_result) != 0) {
        return std::unexpected(DoclingError{DoclingStatus::InvalidOutput, "Docling returned a null output pointer"});
    }

    return document;
}

ConversionResult DocumentConverter::to_markdown(const std::filesystem::path& t_input) const {
    ConvertOptions options = options_;
    options.to = OutputFormat::Markdown;
    return convert(t_input, options);
}

ConversionResult DocumentConverter::to_json(const std::filesystem::path& t_input) const {
    ConvertOptions options = options_;
    options.to = OutputFormat::Json;
    return convert(t_input, options);
}

// ---------------------------------------------------------------------------
// Free functions
// ---------------------------------------------------------------------------

std::optional<std::string> extract_text(const std::filesystem::path& t_input, const ConvertOptions& t_options) {
    DocumentConverter conv(t_options);
    auto result = conv.convert(t_input);
    if (!result)
        return std::nullopt;
    return std::string((*result).text());
}

std::optional<std::string> extract_text(
    std::span<const std::uint8_t> t_bytes, std::string_view t_filename, const ConvertOptions& t_options) {
    DocumentConverter conv(t_options);
    auto result = conv.convert(t_bytes, t_filename);
    if (!result)
        return std::nullopt;
    return std::string((*result).text());
}

std::string_view version() noexcept {
    const char* p_version = docling_version();
    return p_version != nullptr ? std::string_view(p_version) : std::string_view{};
}

} // namespace docling
