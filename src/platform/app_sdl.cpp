// SkyRoads Definitive: the SDL3/OpenGL ES product shell. Its parts live in
// src/platform/shell/ (platform, game session, launcher, editor, ...).

#include "shell/launcher.hpp"
#include "shell/app_log.hpp"

#include <SDL3/SDL_main.h>

using namespace shell;


int main(int argc, char** argv) {
    AppLog log(connect_terminal());
    try {
        const ProductOptions options =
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
            options.data_dir.empty() ? user_data_root() : std::filesystem::path(options.data_dir);
        // Smoke runs leave the log alone, as they do the settings.
        if (options.smoke_frames == 0) log.open(data_root);
        SdlLifetime sdl(!options.no_audio);
        trace("sdl-initialized");
        skyroads::UserDataStore store(data_root);
        skyroads::GameLibrary library(
            default_library_roots(options, store.root()));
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

        // One settings record for every edition. Smoke runs neither read
        // nor write it.
        const bool smoke = options.smoke_frames != 0;
        const std::filesystem::path settings_file = store.settings_path();
        skyroads::Settings settings =
            smoke ? skyroads::original_presentation_settings() : skyroads::load_settings(settings_file, kPhone);
        if (!settings.load_problem.empty()) std::cerr << "skyroads: " << settings.load_problem << std::endl;
        if (options.force_enhanced) settings.presentation = skyroads::ProductPresentationMode::EnhancedGeometry;
        if (options.force_faithful) settings.presentation = skyroads::ProductPresentationMode::FaithfulIndexed;
        if (options.crt) settings.crt = 2;
        SessionHooks hooks;
        ProductPlatform platform(
            options.hidden,
            smoke,
            options.capture_frame,
            settings,
            [&]() {
                if (!smoke) {
                    try {
                        skyroads::save_settings(settings_file, settings);
                    } catch (const std::exception& error) {
                        std::cerr << "skyroads: settings not saved: " << error.what() << std::endl;
                    }
                }
                if (hooks.settings_changed) hooks.settings_changed();
            },
            [&](bool suspended) {
                if (hooks.suspension_changed) hooks.suspension_changed(suspended);
            });

        platform.set_capture_after(options.capture_after);
        if (options.window_width > 0) platform.set_window_size(options.window_width, options.window_height);
        // Direct launch: --assets (one distribution), --game (library
        // lookup), or any non-interactive verification mode.
        std::optional<LaunchTarget> direct;
        ProductOptions run_options = options;
        if (!options.asset_directory.empty()) {
            auto provider = open_distribution(options.asset_directory);
            skyroads::LibraryEntry entry;
            entry.report = skyroads::identify_installation(*provider);
            entry.id = entry.report.content_id;
            entry.provider = provider;
            direct = LaunchTarget{provider, store.installation_dir(entry),
                                  entry.report.profile ? entry.report.profile->title : "",
                                  entry.report.profile, entry.report.content_id};
        } else if (!options.game.empty() || options.smoke_frames != 0
        ) {
            library.scan();
            const skyroads::LibraryEntry* entry =
                options.game.empty() ? nullptr : library.find(options.game);
            if (entry == nullptr && options.game.empty()) {
                for (const auto& e : library.entries()) {
                    if (e.report.playable()) {
                        entry = &e;
                        break;
                    }
                }
            }
            if (entry == nullptr && !options.game.empty() &&
                std::filesystem::exists(options.game)) {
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
                    run_options.pack = entry->pack_data;
                    run_options.pack_pictures = looks.pictures(*entry->pack_data);
                    if (run_options.start_road == 0) run_options.start_road = 1;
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
            EditorSession editor(options, platform, settings, hooks, store, library, *entry,
                                 options.start_road ? options.start_road - 1u : 0u);
            editor.run();
            return 0;
        }
        if (direct) {
            return run_game_session(run_options, platform, settings, hooks, *direct);
        }
        Launcher launcher(options, platform, settings, hooks, store, library);
        return launcher.run();
    } catch (const std::exception& error) {
        std::cerr
            << "skyroads: " << error.what() << std::endl;
        show_fatal_error(log, error.what());
        return 1;
    }
}
