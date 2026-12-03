// Starting a game session from a library entry.
#pragma once

#include "application.hpp"

namespace shell {

class SdlLifetime {
public:
    explicit SdlLifetime(bool audio) {
#if defined(_WIN32)
        SDL_SetHint(SDL_HINT_OPENGL_ES_DRIVER, "1");
        SDL_SetHint(SDL_HINT_VIDEO_FORCE_EGL, "1");
#endif
        // Touches are recognised by the platform (touch_gestures.hpp for the
        // pointer screens, AndroidTouchControls for driving and the original's
        // menus); SDL's mouse events made from them would act a second time.
        SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
        SDL_InitFlags flags =
            SDL_INIT_VIDEO | SDL_INIT_GAMEPAD;
        if (audio) flags |= SDL_INIT_AUDIO;
        if (!SDL_Init(flags)) {
            fail_sdl("SDL_Init");
        }
#if defined(_WIN32)
        // ANGLE loads D3D11 dynamically.  Keep the backend module resident
        // for the process lifetime so late driver-worker completion cannot
        // jump into an unloaded d3d11.dll while SDL releases EGL.
        d3d11_process_pin_ = SDL_LoadObject("d3d11.dll");
        if (d3d11_process_pin_ == nullptr) {
            fail_sdl("SDL_LoadObject (d3d11.dll)");
        }
#endif
    }

    ~SdlLifetime() {
        SDL_Quit();
        // d3d11_process_pin_ is intentionally not unloaded.  Windows releases
        // the process-lifetime reference after every SDL/ANGLE worker is gone.
    }

private:
#if defined(_WIN32)
    void* d3d11_process_pin_ = nullptr;
#endif
};

// Read-only provider over SDL's I/O layer. On Android this reads data
// packaged in the APK's assets/ tree, which std::filesystem cannot see.
class SdlAssetProvider final : public skyroads::AssetProvider {
public:
    explicit SdlAssetProvider(std::string directory)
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
    std::vector<skyroads::AssetEntry> list() const override {
        std::vector<skyroads::AssetEntry> out;
        for (const auto& [key, raw] : files_) out.push_back({key, 0});
        return out;
    }
    bool exists(const std::string& name) const override {
        return files_.count(skyroads::normalize_asset_name(name)) != 0;
    }
    bool read(const std::string& name, std::vector<std::uint8_t>& out) const override {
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
    std::string describe() const override { return "sdl:" + directory_; }
    std::filesystem::path location() const override { return directory_; }
    bool empty() const { return files_.empty(); }

private:
    std::string directory_;
    std::map<std::string, std::string> files_;
};

// Packaged distributions: assets/games/<name>/ (private test builds), or a
// single distribution at the asset root.
void register_packaged_distributions(skyroads::GameLibrary& library) {
#if defined(SKYROADS_PRODUCT_PACKAGED_ASSETS)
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

struct LaunchTarget {
    std::shared_ptr<const skyroads::AssetProvider> provider;
    std::filesystem::path data_dir;
    std::string title;
    const skyroads::EditionProfile* profile = nullptr;
    std::string content_id;
};

std::shared_ptr<const skyroads::AssetProvider> open_distribution(
    const std::string& spec) {
    const auto bang = spec.find("!/");
    if (bang != std::string::npos) {
        return skyroads::open_zip_provider(
            spec.substr(0, bang), spec.substr(bang + 2));
    }
    if (std::filesystem::is_directory(spec)) {
        return skyroads::open_directory_provider(spec);
    }
    // A ZIP: mount the first folder that holds a distribution.
    for (const auto& prefix : skyroads::zip_directory_prefixes(spec)) {
        auto provider = std::shared_ptr<const skyroads::AssetProvider>(
            skyroads::open_zip_provider(spec, prefix));
        if (provider->exists("ROADS.LZS")) return provider;
    }
    throw std::runtime_error("no SkyRoads distribution found in " + spec);
}

int run_game_session(
    const ProductOptions& options,
    ProductPlatform& platform,
    skyroads::Settings& settings,
    SessionHooks& hooks,
    const LaunchTarget& target) {
    const skyroads::AssetProvider& assets = *target.provider;
    ProductPersistence persistence(target.data_dir);
    const skyroads::ProductConfig config =
        persistence.load_config(assets);
    if (!settings.muted && config.muted()) {
        settings.muted = true;
    }
    ProductContent content = ProductContent::load(
        assets, target.profile != nullptr && target.profile->prerelease_demo);
    trace("content-loaded");
    platform.set_window_title(
        target.title.empty() ? "SkyRoads Definitive"
                             : target.title + " - SkyRoads Definitive");
    const skyroads::MusicLayout music =
        skyroads::edition_music_layout(target.profile, content.music().song_count());
    ProductApplication application(
        options, persistence, std::move(content), config, music,
        settings, platform, hooks);
    application.set_content_id(target.content_id);
    if (target.profile != nullptr && target.profile->demo.active()) {
        std::vector<uint8_t> order;
        (void)target.provider->read(target.profile->demo.order_screen, order);
        application.set_demo_gating(target.profile->demo, std::move(order));
    }
    trace("application-constructed");
    return application.run();
}

} // namespace shell
