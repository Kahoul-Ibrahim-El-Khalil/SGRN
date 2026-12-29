// sgrn/lib/s7shell/src/s7shell/doc-assets.cpp
// Standalone embedded documentation asset TU for s7shell so editing
// sgrn/lib/s7shell/README.md does not rebuild `sgrn_s7shell` or its tests.
#include <sgrn/s7shell/S7Shell.hpp>
#include <sgrn/utils/compression.hpp>
#include <doc_assets.hpp>

#include <string>

namespace sgrn::s7shell::shell
{

std::string embeddedDocsMarkdown() {
    const auto* asset = sgrn::s7shell::assets::doc::VFS.find("README.md");
    if (!asset)
        return {};
    auto res = sgrn::utils::compression::decompressStringZstd(asset->compressedView());
    if (res.hasError())
        return {};
    return res.value();
}

} // namespace sgrn::s7shell::shell
