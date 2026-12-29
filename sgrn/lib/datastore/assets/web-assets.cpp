// sgrn/lib/datastore/assets/web-assets.cpp
// Standalone embedded React dashboard TU for sgrn_datastore so editing
// sgrn/web/datastore or documentation/datastore does not rebuild
// `sgrn_datastore_lib`, `sgrn_datastore`'s main.cpp, or any tests.
#include <sgrn/datastore/init/assets.hpp>

#include <drogon/drogon.h>
#include <sgrn/datastore/utils/respond.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/utils/compression.hpp>
#include <sgrn/utils/hashing.hpp>
#include <cctype>
#include <functional>
#include <memory>
#include <mutex>
#include <string_view>
#include <web_assets.hpp>

namespace sgrn::datastore::assets
{

namespace
{

using DashboardAssetHandler = std::function<void(const drogon::HttpRequestPtr&, std::function<void(const drogon::HttpResponsePtr&)>&&)>;

struct CachedAssetResponses {
    drogon::HttpResponsePtr t_compressed;
    drogon::HttpResponsePtr plain;
    drogon::HttpResponsePtr not_modified;
    drogon::HttpResponsePtr error;
    std::string etag;

    std::once_flag plain_init;
    bool plain_init_failed = false;
};

std::string_view cacheControlForAsset(std::string_view t_virtual_path) {
    if (t_virtual_path == "/index.html" || t_virtual_path == "/") {
        return "no-cache";
    }
    if (t_virtual_path.rfind("/assets/", 0) == 0) {
        return "public, max-age=31536000, immutable";
    }
    return "public, max-age=3600";
}

drogon::HttpResponsePtr makeErrorResponse(std::string_view t_message) {
    auto resp = drogon::HttpResponse::newHttpResponse();
    resp->setStatusCode(drogon::k500InternalServerError);
    resp->setBody(std::string(t_message));
    return resp;
}

drogon::HttpResponsePtr makeNotModifiedResponse(const EmbeddedAsset& t_asset, const std::string& t_etag) {
    auto resp = drogon::HttpResponse::newHttpResponse();
    resp->setStatusCode(drogon::k304NotModified);
    resp->addHeader("Vary", "Accept-Encoding");
    resp->addHeader("ETag", t_etag);
    resp->addHeader("Cache-Control", std::string(cacheControlForAsset(t_asset.virtual_path)));
    return resp;
}

void addCommonAssetHeaders(const drogon::HttpResponsePtr& tsp_resp, const EmbeddedAsset& t_asset, const std::string& t_etag) {
    tsp_resp->addHeader("Vary", "Accept-Encoding");
    tsp_resp->addHeader("ETag", t_etag);
    tsp_resp->addHeader("Cache-Control", std::string(cacheControlForAsset(t_asset.virtual_path)));
    tsp_resp->setContentTypeString(std::string(t_asset.content_type));
}

drogon::HttpResponsePtr makeCompressedResponse(const EmbeddedAsset& t_asset, const std::string& t_etag) {
    auto resp = drogon::HttpResponse::newHttpResponse();
    resp->setStatusCode(drogon::k200OK);
    resp->addHeader("Content-Encoding", "zstd");
    addCommonAssetHeaders(resp, t_asset, t_etag);
    resp->setBody(std::string(reinterpret_cast<const char*>(t_asset.compressed_data), t_asset.compressed_size));
    return resp;
}

drogon::HttpResponsePtr makePlainResponse(const EmbeddedAsset& t_asset, const std::string& t_etag) {
    auto decompressed = sgrn::utils::compression::decompressStringZstd(t_asset.compressedView());
    if (decompressed.hasError()) {
        SGRN_ERROR("Dashboard", "Decompress failed for {}: {}", t_asset.virtual_path, decompressed.error());
        return nullptr;
    }
    auto resp = drogon::HttpResponse::newHttpResponse();
    resp->setStatusCode(drogon::k200OK);
    addCommonAssetHeaders(resp, t_asset, t_etag);
    resp->setBody(std::move(decompressed.value()));
    return resp;
}

bool clientSupportsZstd(const drogon::HttpRequestPtr& tsp_req) {
    return tsp_req->getHeader("Accept-Encoding").find("zstd") != std::string::npos;
}

bool clientHasMatchingEtag(const drogon::HttpRequestPtr& tsp_req, const std::string& t_etag) {
    const std::string& if_none_match = tsp_req->getHeader("If-None-Match");
    return !if_none_match.empty() && if_none_match.find(t_etag) != std::string::npos;
}

std::string computeAssetEtag(const EmbeddedAsset& t_asset) {
    return t_asset.etag.empty() ? sgrn::utils::computeEtag(t_asset.compressed_data, t_asset.compressed_size, t_asset.original_size)
                                : std::string(t_asset.etag);
}

DashboardAssetHandler getDashboardAssetHandler(size_t t_asset_index) {
    const EmbeddedAsset* assetPtr = &web::ASSETS[t_asset_index];
    auto tsp_cache = std::make_shared<CachedAssetResponses>();
    tsp_cache->etag = computeAssetEtag(*assetPtr);
    tsp_cache->t_compressed = makeCompressedResponse(*assetPtr, tsp_cache->etag);
    tsp_cache->not_modified = makeNotModifiedResponse(*assetPtr, tsp_cache->etag);
    tsp_cache->error = makeErrorResponse("Failed to decompress asset");

    return
        [assetPtr, tsp_cache](const drogon::HttpRequestPtr& tsp_req, std::function<void(const drogon::HttpResponsePtr&)>&& tsp_callback) {
            try {
                if (clientHasMatchingEtag(tsp_req, tsp_cache->etag)) {
                    tsp_callback(tsp_cache->not_modified);
                    return;
                }
                if (clientSupportsZstd(tsp_req)) {
                    tsp_callback(tsp_cache->t_compressed);
                    return;
                }
                std::call_once(tsp_cache->plain_init, [&]() {
                    tsp_cache->plain = makePlainResponse(*assetPtr, tsp_cache->etag);
                    if (!tsp_cache->plain) {
                        tsp_cache->plain_init_failed = true;
                    }
                });
                if (tsp_cache->plain_init_failed || !tsp_cache->plain) {
                    tsp_callback(tsp_cache->error);
                    return;
                }
                tsp_callback(tsp_cache->plain);
            } catch (const std::exception& e) {
                SGRN_ERROR("Dashboard", "Exception in asset handler for {}: {}", assetPtr->virtual_path, e.what());
                tsp_callback(tsp_cache->error);
            }
        };
}

} // namespace

void registerDashboardAssets() {
    DashboardAssetHandler index_handler;
    bool has_index = false;

    for (size_t t_i = 0; t_i < web::ASSET_COUNT; ++t_i) {
        const auto& t_asset = web::ASSETS[t_i];

        auto handler = getDashboardAssetHandler(t_i);
        // a copy is necessary otherwise this is a dangling reference and causes the process to crash when
        // a web page request is made.
        auto handler_copy = handler;

        if (t_asset.virtual_path == "/index.html") {
            index_handler = handler;
            has_index = true;
        }

        drogon::app().registerHandler(std::string(t_asset.virtual_path), std::move(handler), {drogon::Get});

        if (t_asset.virtual_path == "/index.html") {
            drogon::app().registerHandler("/", std::move(handler_copy), {drogon::Get});
        }
    }

    if (has_index) {
        drogon::app().registerHandlerViaRegex("^/(?!api($|/)|assets($|/)).*$",
            [index_handler](const drogon::HttpRequestPtr& tsp_req, std::function<void(const drogon::HttpResponsePtr&)>&& tsp_callback) {
                if (tsp_req->method() != drogon::Get) {
                    tsp_callback(::sgrn::createTypedResponse(BackendErrorResponse{"Unkown path", drogon::k403Forbidden}));
                    return;
                }
                const std::string& path = tsp_req->path();
                if (path != "/" && path != "/index.html") {
                    auto starts_with = [](std::string_view s, std::string_view p) {
                        return s.size() >= p.size() && s.substr(0, p.size()) == p;
                    };
                    if (path == "/api" || starts_with(path, "/api/") || path == "/assets" || starts_with(path, "/assets/")) {
                        tsp_callback(::sgrn::createTypedResponse(BackendErrorResponse{"Unkown path", drogon::k403Forbidden}));
                        return;
                    }
                    std::string accept = tsp_req->getHeader("Accept");
                    if (accept.empty()) {
                        accept = tsp_req->getHeader("accept");
                    }
                    for (auto& c : accept) {
                        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    }
                    if (accept.find("text/html") == std::string::npos) {
                        tsp_callback(::sgrn::createTypedResponse(BackendErrorResponse{"Unkown path", drogon::k403Forbidden}));
                        return;
                    }
                }
                index_handler(tsp_req, std::move(tsp_callback));
            },
            {drogon::Get});
    }
}

} // namespace sgrn::datastore::assets
