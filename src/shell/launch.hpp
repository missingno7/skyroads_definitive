// Starting a game session from a library entry.
#pragma once

#include "application.hpp"

namespace shell {

struct LaunchTarget {
    std::shared_ptr<const skyroads::AssetProvider> provider;
    std::filesystem::path data_dir;
    std::string title;
    const skyroads::EditionProfile* profile = nullptr;
    std::string content_id;
};

// One distribution by its place: a folder, a ZIP (its first folder that
// holds a distribution) or "archive.zip!/folder/in/it". `spec` is UTF-8
// text (the command line).
std::shared_ptr<const skyroads::AssetProvider> open_distribution(
    const std::string& spec) {
    const auto bang = spec.find("!/");
    if (bang != std::string::npos) {
        return skyroads::open_zip_provider(
            skyroads::path_from_utf8(spec.substr(0, bang)), spec.substr(bang + 2));
    }
    const std::filesystem::path path = skyroads::path_from_utf8(spec);
    if (std::filesystem::is_directory(path)) {
        return skyroads::open_directory_provider(path);
    }
    // A ZIP: mount the first folder that holds a distribution.
    for (const auto& prefix : skyroads::zip_directory_prefixes(path)) {
        auto provider = std::shared_ptr<const skyroads::AssetProvider>(
            skyroads::open_zip_provider(path, prefix));
        if (provider->exists("ROADS.LZS")) return provider;
    }
    throw std::runtime_error("no SkyRoads distribution found in " + spec);
}

// Runs one game session on `target` until it ends. What it plays is the
// request; `audio` false runs it without sound (--no-audio).
int run_game_session(
    SessionRequest request,
    bool audio,
    ProductPlatform& platform,
    skyroads::Settings& settings,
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
    platform.set_window_title(
        target.title.empty() ? "SkyRoads Definitive"
                             : target.title + " - SkyRoads Definitive");
    const skyroads::MusicLayout music =
        skyroads::edition_music_layout(target.profile, content.music().song_count());
    ProductApplication application(
        std::move(request), audio, persistence, std::move(content), config, music,
        settings, platform);
    application.set_content_id(target.content_id);
    if (target.profile != nullptr && target.profile->demo.active()) {
        std::vector<uint8_t> order;
        (void)target.provider->read(target.profile->demo.order_screen, order);
        application.set_demo_gating(target.profile->demo, std::move(order));
    }
    return application.run();
}

} // namespace shell
