// SkyRoads Definitive: the program. Startup (options, log, SDL, library,
// settings, platform), then the launcher, one game session or the editor.
// Its parts live in src/shell/ over the SDL services of src/platform/.

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

#include "app_log.hpp"
#include "build_info.hpp"
#include "edition.hpp"
#include "editor_session.hpp"
#include "file_io.hpp"
#include "game_session.hpp"
#include "launcher.hpp"
#include "library.hpp"
#include "options.hpp"
#include "pack_pictures.hpp"
#include "packaged_assets.hpp"
#include "platform.hpp"
#include "presentation.hpp"
#include "replay.hpp"
#include "sdl_runtime.hpp"
#include "settings.hpp"
#include "user_folders.hpp"

using namespace shell;


int main(int argc, char** argv) {
    AppLog log(connect_terminal());
    try {
        const Options options =
            parse_options(argc, argv);
        if (options.version) {
            std::cout << "SkyRoads Definitive " << SKYROADS_VERSION << " (" << SKYROADS_COMMIT << ")"
                      << std::endl;
            return 0;
        }
        // The window's icon is the executable's (resource 1).
        SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, "1");
        SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, "1");
        // --data: another user data folder (a test that must not touch the
        // player's own packs and settings).
        const std::filesystem::path data_root =
            options.data_dir.empty() ? user_data_root() : skyroads::path_from_utf8(options.data_dir);
        log.open(data_root);
        SdlLifetime sdl(!options.no_audio);
        skyroads::UserDataStore store(data_root);
        skyroads::GameLibrary library(
            default_library_roots(options.library_dirs, store.root()));
        library.set_user_packs_root(store.root() / "packs");
        register_packaged_distributions(library);

        if (options.list_games) {
            library.scan();
            for (const auto& e : library.entries()) {
                std::cout << e.id.substr(0, 12) << "  " << e.title << " - "
                          << e.subtitle << "  ["
                          << skyroads::to_string(e.report.compatibility)
                          << "]  " << e.source_label() << '\n';
            }
            return 0;
        }

        // One settings record for every edition.
        const std::filesystem::path settings_file = store.settings_path();
        skyroads::Settings settings = skyroads::load_settings(settings_file);
        if (!settings.load_problem.empty()) std::cerr << "skyroads: " << settings.load_problem << std::endl;
        if (options.force_enhanced) settings.presentation = skyroads::PresentationMode::EnhancedGeometry;
        if (options.force_faithful) settings.presentation = skyroads::PresentationMode::FaithfulIndexed;
        if (options.crt) settings.crt = 2;
        Platform platform(
            options.capture_frame,
            settings,
            [&]() {
                try {
                    skyroads::save_settings(settings_file, settings);
                } catch (const std::exception& error) {
                    std::cerr << "skyroads: settings not saved: " << error.what() << std::endl;
                }
            });

        platform.set_capture_after(options.capture_after);
        if (options.window_width > 0) platform.set_window_size(options.window_width, options.window_height);
        // Direct launch: --assets (one distribution) or --game (library
        // lookup).
        std::optional<LaunchTarget> direct;
        // What the session plays: --road (without it, the original game from
        // its intro), or --replay with --replay-at.
        SessionRequest request;
        request.start_road = options.start_road;
        request.replay_at = options.replay_at;
        request.capture_frames = options.capture_frames;
        request.capture_seconds = options.capture_seconds;
        request.capture_fps = options.capture_fps;
        if (!options.ghost_file.empty()) {
            auto ghost = skyroads::load_run(skyroads::path_from_utf8(options.ghost_file));
            if (!ghost) throw std::runtime_error("not a readable run: " + options.ghost_file);
            request.ghost = std::make_shared<const skyroads::RunRecord>(std::move(*ghost));
        }
        platform.script_keys(options.keys);
        if (!options.asset_directory.empty()) {
            auto provider = open_distribution(options.asset_directory);
            skyroads::LibraryEntry entry;
            entry.report = skyroads::identify_installation(*provider);
            entry.id = entry.report.content_id;
            entry.provider = provider;
            direct = LaunchTarget{provider, store.installation_dir(entry),
                                  entry.report.profile ? entry.report.profile->title : "",
                                  entry.report.profile, entry.report.content_id};
        } else if (!options.game.empty()) {
            library.scan();
            const skyroads::LibraryEntry* entry = library.find(options.game);
            if (entry == nullptr && std::filesystem::exists(skyroads::path_from_utf8(options.game))) {
                auto provider = open_distribution(options.game);
                skyroads::LibraryEntry e;
                e.report = skyroads::identify_installation(*provider);
                e.id = e.report.content_id;
                e.provider = provider;
                direct = LaunchTarget{provider, store.installation_dir(e), {},
                                      e.report.profile, e.report.content_id};
            } else if (entry == nullptr) {
                throw std::runtime_error(
                    "no matching game in the library (use --list-games)");
            } else {
                if (!entry->report.playable()) {
                    throw std::runtime_error(
                        "selected game is not playable: " + entry->title);
                }
                if (entry->pack) {
                    // A pack plays its own maps (--road: which one), as
                    // from the launcher.
                    LookResolver looks{library};
                    request.pack = entry->pack_data;
                    request.pack_pictures = looks.pictures(*entry->pack_data);
                }
                direct = LaunchTarget{entry->provider,
                                      store.installation_dir(*entry),
                                      entry->title, entry->report.profile,
                                      entry->report.content_id};
            }
        }
        if (!options.edit_game.empty()) {
            library.scan();
            const skyroads::LibraryEntry* entry = library.find(options.edit_game);
            if (entry == nullptr || !entry->own_pack()) {
                throw std::runtime_error("--edit takes one of your packs: " + options.edit_game);
            }
            EditorSession editor(platform, settings, store, library, *entry,
                                 options.start_road ? options.start_road - 1u : 0u);
            editor.run();
            return 0;
        }
        if (direct) {
            if (!options.replay_file.empty()) {
                auto loaded = skyroads::load_run(skyroads::path_from_utf8(options.replay_file));
                if (!loaded) {
                    std::cerr << "skyroads: not a readable run: " << options.replay_file << '\n';
                    return 1;
                }
                request.replay = std::make_shared<const skyroads::RunRecord>(std::move(*loaded));
            }
            return run_game_session(std::move(request), platform, settings, *direct);
        }
        Launcher launcher(platform, settings, store, library);
        return launcher.run();
    } catch (const std::exception& error) {
        std::cerr
            << "skyroads: " << error.what() << std::endl;
        show_fatal_error(log, error.what());
        return 1;
    }
}
