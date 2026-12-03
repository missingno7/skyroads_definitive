// Game data packaged with the app (an Android APK's assets/ tree), read
// through SDL's I/O layer because std::filesystem cannot see it.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "asset_provider.hpp"

namespace skyroads {
class GameLibrary;
}

namespace shell {

// Read-only provider over SDL's I/O layer. On Android this reads data
// packaged in the APK's assets/ tree, which std::filesystem cannot see.
class SdlAssetProvider final : public skyroads::AssetProvider {
public:
    explicit SdlAssetProvider(std::string directory);

    std::vector<skyroads::AssetEntry> list() const override;
    bool exists(const std::string& name) const override;
    bool read(const std::string& name, std::vector<std::uint8_t>& out) const override;
    std::string describe() const override;
    std::filesystem::path location() const override;
    bool empty() const { return files_.empty(); }

private:
    std::string directory_;
    std::map<std::string, std::string> files_;
};

// Packaged distributions: assets/games/<name>/ (private test builds), or a
// single distribution at the asset root. Nothing to add outside Android.
void register_packaged_distributions(skyroads::GameLibrary& library);

} // namespace shell
