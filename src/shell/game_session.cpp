#include "game_session.hpp"

#include <SDL3/SDL.h>

#include <exception>
#include <iostream>
#include <random>
#include <stdexcept>
#include <utility>

#include "asset_provider.hpp"
#include "file_io.hpp"
#include "gameplay_session.hpp"
#include "pack.hpp"
#include "product_config.hpp"
#include "product_music_mixer.hpp"
#include "product_platform.hpp"
#include "replay.hpp"
#include "roads_archive.hpp"
#include "settings.hpp"

namespace shell {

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
    GameSession session(
        std::move(request), audio, persistence, std::move(content), config, music,
        settings, platform);
    session.set_content_id(target.content_id);
    if (target.profile != nullptr && target.profile->demo.active()) {
        std::vector<uint8_t> order;
        (void)target.provider->read(target.profile->demo.order_screen, order);
        session.set_demo_gating(target.profile->demo, std::move(order));
    }
    return session.run();
}

GameSession::GameSession(
    SessionRequest request,
    bool audio,
    ProductPersistence& persistence,
    ProductContent content,
    skyroads::ProductConfig config,
    skyroads::MusicLayout music,
    skyroads::Settings& settings,
    ProductPlatform& platform)
    : request_(std::move(request)),
      persistence_(&persistence),
      content_(std::move(content)),
      settings_(settings),
      platform_(platform),
      input_(
          platform_, content_.demo(), bridge_),
      video_(platform_, bridge_),
      audio_(
          content_.sfx(), content_.music(),
          content_.intro_sample(),
          audio),
      gameplay_audio_(
          content_.sfx(), audio_, settings_, content_.sampled_sfx()),
      flow_(
          config, content_.ui().help.size(),
          content_.music().song_count(), music) {
    audio_.apply_settings(settings_);
    // While this session runs it hears the platform: changed settings
    // reach its sound output, which is suspended with the app.
    platform_.set_session_listener(
        [this]() { settings_changed(); },
        [this](bool suspended) { audio_.set_suspended(suspended); });
    // The callback receives this as userdata, so install it only after
    // the complete application member graph has been constructed.
    audio_.start();
}

GameSession::~GameSession() {
    platform_.clear_session_listener();
}

void GameSession::set_demo_gating(skyroads::DemoGating gating,
                                  std::vector<uint8_t> order_screen) {
    demo_ = std::move(gating);
    order_screen_bytes_ = std::move(order_screen);
}

int GameSession::run() {
    if (request_.replay) {
        const std::shared_ptr<const skyroads::RunRecord> run = request_.replay;
        start_road_music();
        if (!run->map.empty()) {
            // A pack map's run plays on that map.
            const skyroads::Pack* pack = request_.pack.get();
            std::size_t index = pack ? pack->maps.size() : 0;
            for (std::size_t k = 0; pack && k < pack->maps.size(); ++k) {
                if (pack->maps[k].id == run->map) index = k;
            }
            if (pack == nullptr || index == pack->maps.size()) {
                std::cerr << "skyroads: this run belongs to a pack map; open it from its pack\n";
                return 1;
            }
            watch_replay(*run, pack_map(index));
        } else if (run->road >= 1 && run->road <= skyroads::kPlayableLevelCount) {
            watch_replay(*run, game_road(run->road - 1u));
        }
        return 0;
    }
    if (request_.pack) {
        // A pack, from the chosen map.
        return play_pack(request_.start_road ? request_.start_road - 1u : 0u);
    }
    if (request_.start_road != 0) {
        // Launcher play (and --road): the native road loop.
        const int status = play_roads(request_.start_road);
        persistence_->save_config(flow_.config());
        return status;
    }
    return play_original_game();
}

void GameSession::apply_effects(
    const skyroads::ProductFlowEffects& effects) {
    for (const auto& effect : effects) {
        switch (effect.kind) {
        case skyroads::ProductFlowEffectKind::PlaySong: {
            const auto result =
                audio_.start_song(effect.value);
            if (result !=
                skyroads::ProductMusicSubmitResult::Accepted) {
                throw std::runtime_error(
                    "product music command queue rejected song");
            }
            break;
        }
        case skyroads::ProductFlowEffectKind::SaveConfig:
            persistence_->save_config(flow_.config());
            break;
        case skyroads::ProductFlowEffectKind::Quit:
            return;
        default:
            // Drawing and gameplay effects are represented by the flow's
            // typed current screen and handled by the outer product loop.
            break;
        }
    }
}

skyroads::ProductGameResult GameSession::product_game_result(
    const skyroads::ProductRunResult& result) {
    const uint16_t value =
        result.game.result.target_return_value();
    if (value > static_cast<uint16_t>(
                    skyroads::ProductGameResult::Abort)) {
        throw std::runtime_error(
            "gameplay returned an unknown product result");
    }
    return static_cast<skyroads::ProductGameResult>(value);
}

skyroads::GameplayControlDevice
GameSession::gameplay_control_device() const {
    // SKYROADS.CFG keeps the raw word (any value passes its checksum);
    // anything unknown plays with the keyboard.
    switch (static_cast<skyroads::ProductControlDevice>(flow_.config().control_device)) {
    case skyroads::ProductControlDevice::Joystick:
        return skyroads::GameplayControlDevice::Joystick;
    case skyroads::ProductControlDevice::Mouse:
        return skyroads::GameplayControlDevice::Mouse;
    default:
        return skyroads::GameplayControlDevice::Keyboard;
    }
}

void GameSession::settings_changed() {
    audio_.apply_settings(settings_);
}

void GameSession::start_road_music() {
    apply_effects(flow_.restore_level_select(0));
    skyroads::ProductTickInput in;
    in.command = skyroads::ProductFlowInput::Confirm;
    in.pressed = true;
    apply_effects(flow_.input(in, next_random()));
}

std::uint64_t GameSession::timer_noise_seed() {
    std::uint64_t seed = SDL_GetPerformanceCounter();
    try {
        std::random_device device;
        seed ^= (std::uint64_t(device()) << 32) ^ device();
    } catch (const std::exception&) {
    }
    return seed;
}

} // namespace shell
