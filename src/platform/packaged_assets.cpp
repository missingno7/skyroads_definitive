#include "packaged_assets.hpp"

#include <SDL3/SDL.h>

#include <exception>
#include <memory>
#include <stdexcept>
#include <utility>

#include "library.hpp"

namespace shell {

SdlAssetProvider::SdlAssetProvider(std::string directory)
    : directory_(std::move(directory)) {
    SDL_EnumerateDirectory(
        directory_.c_str(),
        [](void* user, const char*, const char* name) -> SDL_EnumerationResult {
            auto* self = static_cast<SdlAssetProvider*>(user);
            try {
                self->files_.emplace(skyroads::normalize_asset_name(name), name);
            } catch (const std::exception&) {
            }
            return SDL_ENUM_CONTINUE;
        },
        this);
}

std::vector<skyroads::AssetEntry> SdlAssetProvider::list() const {
    std::vector<skyroads::AssetEntry> out;
    for (const auto& [key, raw] : files_) out.push_back({key, 0});
    return out;
}

bool SdlAssetProvider::exists(const std::string& name) const {
    return files_.count(skyroads::normalize_asset_name(name)) != 0;
}

bool SdlAssetProvider::read(const std::string& name, std::vector<std::uint8_t>& out) const {
    const auto it = files_.find(skyroads::normalize_asset_name(name));
    out.clear();
    if (it == files_.end()) return false;
    const std::string path = directory_.empty() ? it->second : directory_ + "/" + it->second;
    std::size_t size = 0;
    void* data = SDL_LoadFile(path.c_str(), &size);
    if (data == nullptr) {
        throw std::runtime_error("cannot read " + path + ": " + SDL_GetError());
    }
    out.assign(static_cast<const std::uint8_t*>(data),
               static_cast<const std::uint8_t*>(data) + size);
    SDL_free(data);
    return true;
}

std::string SdlAssetProvider::describe() const { return "sdl:" + directory_; }

std::filesystem::path SdlAssetProvider::location() const { return directory_; }

void register_packaged_distributions(skyroads::GameLibrary& library) {
#if defined(__ANDROID__)
    std::vector<std::string> folders;
    SDL_EnumerateDirectory(
        "games",
        [](void* user, const char*, const char* name) -> SDL_EnumerationResult {
            static_cast<std::vector<std::string>*>(user)->push_back(name);
            return SDL_ENUM_CONTINUE;
        },
        &folders);
    for (const auto& folder : folders) {
        auto provider = std::make_shared<SdlAssetProvider>("games/" + folder);
        if (!provider->empty() && provider->exists("ROADS.LZS")) {
            library.add_external(provider, "apk:games/" + folder);
        }
    }
    auto root = std::make_shared<SdlAssetProvider>(std::string());
    if (root->exists("ROADS.LZS")) library.add_external(root, "apk:assets");
#else
    (void)library;
#endif
}

} // namespace shell
