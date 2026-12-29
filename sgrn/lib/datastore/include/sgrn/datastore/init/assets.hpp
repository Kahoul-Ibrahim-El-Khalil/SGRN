#pragma once

namespace sgrn::datastore::assets
{

/// Register Drogon HTTP routes for the embedded React dashboard SPA.
/// Implemented in the standalone `sgrn_datastore_web_assets` static library
/// so editing `sgrn/web/datastore` or `documentation/datastore` does not
/// rebuild `sgrn_datastore_lib`, `sgrn_datastore`'s main.cpp, or any tests.
void registerDashboardAssets();

} // namespace sgrn::datastore::assets
