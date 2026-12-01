// SkyRoads Definitive: the SDL3/OpenGL ES product shell. Its parts live in
// src/platform/shell/ (platform, game session, launcher, editor, ...).

#include "shell/launcher.hpp"

#include <SDL3/SDL_main.h>

using namespace shell;


int main(int argc, char** argv) {
    try {
        const ProductOptions options =
            parse_options(argc, argv);
        SdlLifetime sdl(!options.no_audio);
        trace("sdl-initialized");
        skyroads::UserDataStore store(user_data_root());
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

        const ProductPersistence shared(std::filesystem::path(), store.root());
        skyroads::ProductRuntimeSettings settings =
            shared.load_runtime_settings(compiled_product_runtime_platform());
        SessionHooks hooks;
        ProductPlatform platform(
            options.hidden,
            options.smoke_frames != 0,
            options.force_enhanced,
            options.force_faithful,
            options.force_no_interpolation,
            options.force_no_performance_overlay,
            options.original_resolution,
            options.force_no_widescreen,
            options.force_vga_aspect,
            options.capture_frame,
            settings,
            [&]() {
                if (hooks.settings_changed) hooks.settings_changed();
            },
            [&](bool suspended) {
                if (hooks.suspension_changed) hooks.suspension_changed(suspended);
            });

        platform.set_capture_after(options.capture_after);
        if (options.window_width > 0) platform.set_window_size(options.window_width, options.window_height);
        {
            ExtendedSettings extended = load_extended_settings(store.root() / "settings.json");
            if (options.crt > 0.0f) extended.crt = 2;
            platform.set_extended(extended);
            const std::filesystem::path file = store.root() / "settings.json";
            platform.set_extended_changed([&platform, file]() {
                save_extended_settings(file, platform.extended());
            });
        }
        // Direct launch: --assets (one distribution), --game (library
        // lookup), or any non-interactive verification mode.
        std::optional<LaunchTarget> direct;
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
            return run_game_session(options, platform, settings, hooks,
                                    store.root(), *direct);
        }
        Launcher launcher(options, platform, settings, hooks, store, library);
        return launcher.run();
    } catch (const std::exception& error) {
        std::cerr
            << "skyroads: " << error.what() << '\n';
        return 1;
    }
}
