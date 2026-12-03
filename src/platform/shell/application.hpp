// A game session: intro, menus, roads, packs, results and replays.
#pragma once

#include "gameplay_adapters.hpp"

namespace shell {

// intro.c loads INTRO.LZS as: background (1 palette), flash (2 palettes),
// then TITLES credit cards (2 fade palettes each). TITLES is an edition
// compile-time constant: 7 in the 1993 release, 8 in the 1994-era builds.
bool intro_geometry_valid(const ProductUiAssets& assets) {
    return assets.intro.size() >= 3 &&
        assets.intro_palettes.size() == 3u + 2u * (assets.intro.size() - 2u);
}

skyroads::ProductUiSurface make_intro_animation_surface(
    const ProductUiAssets& assets,
    const skyroads::IntroAnimation& animation) {
    if (!intro_geometry_valid(assets)) {
        throw std::runtime_error(
            "INTRO.LZS decoded stream count differs");
    }
    // Do not compose this through make_intro_background_surface(): that
    // briefly nests two 320x200 surfaces on the SDL entry thread's stack.
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.intro[0], 0, false);
    if (animation.palette.size() > surface.palette.size()) {
        throw std::runtime_error(
            "ANIM.LZS palette exceeds indexed output");
    }
    surface.palette.fill({});
    for (std::size_t index = 0;
         index < animation.palette.size(); ++index) {
        surface.palette[index] = animation.palette[index];
    }
    return surface;
}

skyroads::ProductUiSurface make_intro_card_surface(
    const ProductUiAssets& assets,
    std::size_t stream_index) {
    if (!intro_geometry_valid(assets) ||
        stream_index == 0 || stream_index >= assets.intro.size()) {
        throw std::out_of_range(
            "intro card stream is out of range");
    }
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.intro[0], 0, false);
    skyroads::product_ui_draw_archive(
        surface, assets.intro[stream_index],
        stream_index == 1 ? 50 : 160, true);
    return surface;
}

void install_ui_palette_band(
    skyroads::ProductUiSurface& surface,
    const std::vector<skyroads::PicturePaletteColor>& palette,
    std::size_t base) {
    if (base > surface.palette.size() ||
        palette.size() > surface.palette.size() - base) {
        throw std::out_of_range(
            "product UI raw palette band exceeds 256 entries");
    }
    for (std::size_t index = 0; index < palette.size(); ++index) {
        surface.palette[base + index] = palette[index];
    }
}

skyroads::ProductUiSurface make_main_menu_fade_surface(
    const ProductUiAssets& assets,
    const skyroads::IntroAnimation& animation,
    std::size_t time,
    std::optional<std::size_t> cursor = std::nullopt) {
    if (!intro_geometry_valid(assets) ||
        assets.main_menu.size() != 1 ||
        assets.main_menu[0].pictures.size() != 3 ||
        time > 50 ||
        (cursor && *cursor >= 3)) {
        throw std::runtime_error(
            "main-menu source asset geometry differs");
    }
    skyroads::ProductUiSurface surface =
        make_intro_animation_surface(
            assets, animation);
    // Recreate the background left by the completed/skipped ANIM stream.
    // The final authored patch restores the original background while
    // ANIM's complete live DAC remains installed.
    for (const auto& frame : animation.frames) {
        skyroads::paint_intro_animation_frame(
            surface.pixels.data(), surface.pixels.size(), frame);
    }
    skyroads::product_ui_draw_picture(
        surface, assets.intro[1].pictures[0], 50, true);
    install_ui_palette_band(
        surface, assets.intro_palettes[2], 50);
    // SDL's Android entry thread has a materially smaller stack than the
    // desktop process. Keep this optional full-screen saved background off
    // that stack; it is only needed when restoring a cursor's transparent
    // pixels and does not affect the indexed composition itself.
    std::unique_ptr<skyroads::IndexedFrame> menu_background;
    if (cursor) {
        menu_background = std::make_unique<skyroads::IndexedFrame>(
            surface.pixels);
    }
    skyroads::product_ui_draw_picture(
        surface, assets.intro[2].pictures[0], 160, true);
    skyroads::product_ui_install_palette(
        surface, assets.main_menu[0], 190);

    const int percentage =
        static_cast<int>(time * 100u / 50u);
    const auto& from = assets.intro_palettes[3];
    const auto& to = assets.intro_palettes[4];
    if (from.size() != to.size()) {
        throw std::runtime_error(
            "main-menu fade palette pair differs");
    }
    for (std::size_t index = 0; index < from.size(); ++index) {
        auto interpolate = [percentage](
                               uint8_t first,
                               uint8_t second) {
            return static_cast<uint8_t>(
                static_cast<int>(first) +
                (static_cast<int>(second) -
                 static_cast<int>(first)) *
                    percentage / 100);
        };
        surface.palette[160u + index] = {
            interpolate(from[index].red, to[index].red),
            interpolate(from[index].green, to[index].green),
            interpolate(from[index].blue, to[index].blue),
        };
    }
    if (cursor) {
        // main_menu() does not alpha-composite a new cursor over the
        // previous VGA image.  Its init_mix(bkgrpic, VGA, 1, 0) copies the
        // private background wherever the selected PICT contains local
        // index zero.  This erases portions of fadepic that lie inside the
        // cursor rectangle; ordinary transparent drawing is only
        // accidentally equivalent for the first menu item.
        const skyroads::IndexedPicture& picture =
            assets.main_menu[0].pictures[*cursor];
        for (std::size_t row = 0; row < picture.lines; ++row) {
            const std::size_t destination =
                static_cast<std::size_t>(
                    picture.destination_offset) +
                row * skyroads::kFaithfulWidth;
            if (destination > surface.pixels.size() ||
                picture.line_length >
                    surface.pixels.size() - destination) {
                throw std::out_of_range(
                    "main-menu cursor exceeds 320x200");
            }
            const std::size_t source =
                row * picture.line_length;
            for (std::size_t column = 0;
                 column < picture.line_length; ++column) {
                const uint8_t local =
                    picture.pixels[source + column];
                surface.pixels[destination + column] =
                    local == 0u
                    ? (*menu_background)[destination + column]
                    : static_cast<uint8_t>(190u + local);
            }
        }
    }
    return surface;
}

skyroads::ProductUiSurface make_main_menu_surface(
    const ProductUiAssets& assets,
    const skyroads::IntroAnimation& animation,
    std::size_t cursor) {
    return make_main_menu_fade_surface(
        assets, animation, 50, cursor);
}

skyroads::ProductUiSurface make_main_menu_exit_surface(
    const ProductUiAssets& assets,
    const skyroads::IntroAnimation& animation,
    std::size_t cursor,
    std::size_t time) {
    if (time > 36) {
        throw std::out_of_range(
            "main-menu exit fade time exceeds FADE_TIME");
    }
    skyroads::ProductUiSurface surface =
        make_main_menu_surface(assets, animation, cursor);
    // menu_palette is initialized from ANIM's complete palette before
    // main_menu() loads its background, flash, and cursor bands.  The
    // separately allocated text-fade palettes affect the live DAC only; they
    // do not replace menu_palette[160..189], which fade(menu_palette, ...)
    // restores on exit.
    surface.palette.fill({});
    for (std::size_t index = 0;
         index < animation.palette.size(); ++index) {
        surface.palette[index] = animation.palette[index];
    }
    install_ui_palette_band(
        surface, assets.intro_palettes[0], 0);
    install_ui_palette_band(
        surface, assets.intro_palettes[2], 50);
    skyroads::product_ui_install_palette(
        surface, assets.main_menu[0], 190);
    const int percentage =
        static_cast<int>(time * 100u / 36u);
    for (auto& color : surface.palette) {
        auto fade = [percentage](uint8_t component) {
            return static_cast<uint8_t>(
                static_cast<int>(component) +
                -static_cast<int>(component) *
                    percentage / 100);
        };
        color.red = fade(color.red);
        color.green = fade(color.green);
        color.blue = fade(color.blue);
    }
    return surface;
}

skyroads::ProductUiSurface make_settings_surface(
    const ProductUiAssets& assets,
    const skyroads::ProductFlow& flow) {
    if (assets.settings.size() != 2) {
        throw std::runtime_error(
            "SETMENU.LZS decoded stream count differs");
    }
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.settings[0], 200, false);
    skyroads::product_ui_install_palette(
        surface, assets.settings[1], 250);
    const std::size_t cursor = flow.settings_cursor();
    if (assets.settings[1].pictures.size() != 10 ||
        cursor >= 5) {
        throw std::runtime_error(
            "SETMENU.LZS cursor picture geometry differs");
    }
    for (std::size_t index = 0; index < 5; ++index) {
        const bool selected =
            index == std::min<std::size_t>(
                flow.config().control_device, 2u) ||
            index == std::min<std::size_t>(
                flow.config().silence, 1u) + 3u;
        if (selected) {
            skyroads::product_ui_draw_picture(
                surface,
                assets.settings[1].pictures[index + 5u],
                250, true);
        }
    }
    skyroads::product_ui_draw_picture(
        surface, assets.settings[1].pictures[cursor],
        250, true);
    return surface;
}

skyroads::ProductUiSurface make_help_surface(
    const ProductUiAssets& assets,
    std::size_t page) {
    if (page >= assets.help.size()) {
        throw std::out_of_range(
            "help page is out of range");
    }
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.help[page], 200, false);
    return surface;
}

skyroads::ProductUiSurface make_level_surface(
    const ProductUiAssets& assets,
    const skyroads::ProductFlow& flow,
    bool draw_cursor = true) {
    if (assets.level_select.size() != 2) {
        throw std::runtime_error(
            "GOMENU.LZS decoded stream count differs");
    }
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.level_select[0], 0, false);
    skyroads::product_ui_install_palette(
        surface, assets.level_select[1], 240);
    if (assets.level_select[1].pictures.size() != 1) {
        throw std::runtime_error(
            "GOMENU.LZS completion marker geometry differs");
    }
    const std::size_t selected = flow.selected_level();
    for (std::size_t level = 0;
         level < skyroads::kProductLevelCount; ++level) {
        const std::size_t within = level % 15u;
        const uint32_t marker_x =
            112u + (level >= 15u ? 160u : 0u);
        const uint32_t marker_y =
            14u + static_cast<uint32_t>(within / 3u) * 39u +
            static_cast<uint32_t>(within % 3u) * 9u;
        const uint16_t completions =
            std::min<uint16_t>(
                flow.config().road_completed[level], 7u);
        for (uint16_t count = 0;
             count < completions; ++count) {
            skyroads::product_ui_draw_picture_at(
                surface,
                assets.level_select[1].pictures[0],
                marker_y * 320u + marker_x +
                    static_cast<uint32_t>(count) * 7u,
                240, false);
        }
    }

    if (draw_cursor) {
        // Original draw_road_cursor: a 48x9 hollow border positioned over
        // the selected road slot.  Palette index WORLD_COLOR+1 is index 1.
        const std::size_t within = selected % 15u;
        const int x = 62 + (selected >= 15u ? 160 : 0);
        const int y =
            12 + static_cast<int>(within / 3u) * 39 +
            static_cast<int>(within % 3u) * 9;
        skyroads::product_ui_rect(surface, x, y, 48, 1, 1);
        skyroads::product_ui_rect(surface, x, y + 8, 48, 1, 1);
        skyroads::product_ui_rect(surface, x, y + 1, 1, 7, 1);
        skyroads::product_ui_rect(surface, x + 47, y + 1, 1, 7, 1);
    }
    return surface;
}

skyroads::ProductUiSurface make_level_fade_surface(
    const ProductUiAssets& assets,
    const skyroads::ProductFlow& flow,
    std::size_t time,
    bool draw_cursor = false) {
    if (time > 36) {
        throw std::out_of_range(
            "level-select fade time exceeds FADE_TIME");
    }
    skyroads::ProductUiSurface surface =
        make_level_surface(assets, flow, draw_cursor);
    const int percentage =
        static_cast<int>(time * 100u / 36u);
    for (auto& color : surface.palette) {
        color.red = static_cast<uint8_t>(
            static_cast<int>(color.red) * percentage / 100);
        color.green = static_cast<uint8_t>(
            static_cast<int>(color.green) * percentage / 100);
        color.blue = static_cast<uint8_t>(
            static_cast<int>(color.blue) * percentage / 100);
    }
    return surface;
}

skyroads::ProductUiSurface make_level_exit_surface(
    const ProductUiAssets& assets,
    const skyroads::ProductFlow& flow,
    std::size_t time) {
    if (time > 36) {
        throw std::out_of_range(
            "level-select exit time exceeds FADE_TIME");
    }
    skyroads::ProductUiSurface surface =
        make_level_surface(assets, flow, true);
    const int percentage =
        static_cast<int>(time * 100u / 36u);
    for (auto& color : surface.palette) {
        auto fade = [percentage](uint8_t component) {
            return static_cast<uint8_t>(
                static_cast<int>(component) +
                -static_cast<int>(component) *
                    percentage / 100);
        };
        color.red = fade(color.red);
        color.green = fade(color.green);
        color.blue = fade(color.blue);
    }
    return surface;
}

skyroads::ProductGameResult product_game_result(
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

// Platform callbacks are routed to whichever game session is active, so the
// window and GL context survive switching between library entries.
struct SessionHooks {
    std::function<void()> settings_changed;
    std::function<void(bool)> suspension_changed;
};

class ProductApplication {
public:
    ProductApplication(
        const ProductOptions& options,
        ProductPersistence& persistence,
        ProductContent content,
        skyroads::ProductConfig config,
        skyroads::MusicLayout music,
        skyroads::Settings& settings,
        ProductPlatform& platform,
        SessionHooks& hooks)
        : options_(options),
          persistence_(&persistence),
          content_(std::move(content)),
          settings_(settings),
          platform_(platform),
          hooks_(&hooks),
          input_(
              platform_, content_.demo(), bridge_),
          video_(platform_, bridge_),
          audio_(
              content_.sfx(), content_.music(),
              content_.intro_sample(),
              !options.no_audio),
          gameplay_audio_(
              content_.sfx(), audio_, settings_, content_.sampled_sfx()),
          flow_(
              config, content_.ui().help.size(),
              content_.music().song_count(), music) {
        audio_.apply_settings(settings_);
        hooks_->settings_changed = [this]() { settings_changed(); };
        hooks_->suspension_changed = [this](bool suspended) {
            audio_.set_suspended(suspended);
        };
        // The callback receives this as userdata, so install it only after
        // the complete application member graph has been constructed.
        audio_.start();
    }

    ~ProductApplication() {
        hooks_->settings_changed = nullptr;
        hooks_->suspension_changed = nullptr;
    }

    ProductApplication(const ProductApplication&) = delete;
    ProductApplication& operator=(const ProductApplication&) = delete;

    // Edition content id, written into recorded runs.
    void set_content_id(std::string id) { content_id_ = std::move(id); }

    void set_demo_gating(skyroads::DemoGating gating,
                         std::vector<uint8_t> order_screen) {
        demo_ = std::move(gating);
        order_screen_bytes_ = std::move(order_screen);
    }

    int run() {
        if (options_.smoke_frames != 0) {
            return run_smoke();
        }
        if (options_.replay || !options_.replay_file.empty()) {
            std::shared_ptr<const skyroads::RunRecord> run = options_.replay;
            if (!run) {
                auto loaded = skyroads::load_run(options_.replay_file);
                if (!loaded) {
                    std::cerr << "skyroads: not a readable run: " << options_.replay_file << '\n';
                    return 1;
                }
                run = std::make_shared<const skyroads::RunRecord>(std::move(*loaded));
            }
            start_road_music();
            if (!run->map.empty()) {
                // A pack map's run plays on that map.
                const skyroads::Pack* pack = options_.pack.get();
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
        if (options_.pack) {
            // A pack, from the chosen map.
            return play_pack(options_.start_road ? options_.start_road - 1u : 0u);
        }
        if (options_.start_road != 0) {
            // Launcher play (and --road): the native road loop.
            const int status = play_roads(options_.start_road);
            if (persistent_writes_enabled()) persistence_->save_config(flow_.config());
            return status;
        }
        apply_effects(flow_.start());
        bool has_last_screen = false;
        skyroads::ProductFlowScreen last_screen = skyroads::ProductFlowScreen::Intro;
        while (!platform_.quitting() &&
               flow_.screen() !=
                   skyroads::ProductFlowScreen::Exit) {
            const skyroads::ProductFlowScreen screen =
                flow_.screen();
            if (screen ==
                skyroads::ProductFlowScreen::Intro) {
                const bool skipped = show_intro();
                main_menu_entry_pending_ = skipped;
                apply_effects(flow_.finish_intro(skipped));
                has_last_screen = false;
                continue;
            }
            if (screen ==
                skyroads::ProductFlowScreen::AttractGameplay) {
                const auto result = run_road(
                    true, 0,
                    std::numeric_limits<std::uint64_t>::max());
                apply_effects(flow_.finish_game(
                    product_game_result(result)));
                has_last_screen = false;
                continue;
            }
            if (screen ==
                skyroads::ProductFlowScreen::PlayerGameplay) {
                const bool preview =
                    demo_.active() &&
                    flow_.selected_level() >= demo_.full_roads;
                const bool keep_records = !preview && !options_.playtest &&
                                          persistent_writes_enabled() &&
                                          !persistence_->directory().empty();
                std::optional<skyroads::RunRecord> record;
                const auto result = run_road(
                    false, flow_.selected_level(),
                    std::numeric_limits<std::uint64_t>::max(),
                    preview, keep_records ? &record : nullptr);
                if (keep_records) {
                    // Stats and runs, as in the launcher's road loop.
                    keep_run(game_road(flow_.selected_level()),
                             result.game.result.exit ==
                                 skyroads::GameplaySessionExit::RoadCompleted,
                             result, record);
                }
                if (preview) {
                    // sky2.c: a show_level_only preview always ends with
                    // the order-information screen of the edition.
                    show_order_screen();
                    apply_effects(flow_.finish_game(
                        skyroads::ProductGameResult::Abort));
                } else {
                    apply_effects(flow_.finish_game(
                        product_game_result(result)));
                }
                level_select_game_return_pending_ = true;
                has_last_screen = false;
                continue;
            }

            skyroads::ProductUiSurface surface =
                surface_for_screen(screen);
            if (screen ==
                    skyroads::ProductFlowScreen::MainMenu &&
                main_menu_entry_pending_) {
                show_main_menu_entry();
                main_menu_entry_pending_ = false;
                last_screen = screen;
                has_last_screen = true;
                continue;
            } else if (screen ==
                           skyroads::ProductFlowScreen::LevelSelect &&
                       level_select_game_return_pending_) {
                show_level_select_game_return();
                level_select_game_return_pending_ = false;
                last_screen = screen;
                has_last_screen = true;
                continue;
            } else if (screen ==
                           skyroads::ProductFlowScreen::LevelSelect &&
                       level_select_entry_pending_) {
                show_level_select_entry();
                level_select_entry_pending_ = false;
                last_screen = screen;
                has_last_screen = true;
                continue;
            } else if (!has_last_screen || last_screen != screen) {
                platform_.fade_indexed(surface, true, 9);
                last_screen = screen;
                has_last_screen = true;
            } else {
                platform_.present_indexed(
                    surface.pixels, surface.palette);
            }
            platform_.pump_events();
            if (platform_.input().consume_pressed(
                    ProductAction::Overlay)) {
                platform_.open_settings(&surface);
            }
            const skyroads::ProductTickInput command =
                platform_.input().consume_flow_input();
            if (command.pressed) {
                if (screen ==
                        skyroads::ProductFlowScreen::MainMenu &&
                    command.command ==
                        skyroads::ProductFlowInput::Confirm &&
                    flow_.main_menu_cursor() == 0) {
                    show_main_menu_exit();
                    level_select_entry_pending_ = true;
                }
                if (screen ==
                        skyroads::ProductFlowScreen::LevelSelect &&
                    command.command ==
                        skyroads::ProductFlowInput::Confirm &&
                    demo_.active() &&
                    flow_.selected_level() >= demo_.preview_roads) {
                    // intro.c road menu: RET on a road the demo does not
                    // include shows the order screen and stays in the menu.
                    show_order_screen();
                    has_last_screen = false;
                    continue;
                }
                if (screen ==
                        skyroads::ProductFlowScreen::LevelSelect &&
                    command.command ==
                        skyroads::ProductFlowInput::Confirm) {
                    show_level_select_exit();
                }
                const auto effects =
                    flow_.input(command, next_random());
                apply_effects(effects);
                if (screen ==
                        skyroads::ProductFlowScreen::Settings &&
                    settings_.muted != flow_.config().muted()) {
                    settings_.muted = flow_.config().muted();
                    platform_.notify_settings_changed();
                }
                has_last_screen = flow_.screen() == screen;
                if (has_last_screen) {
                    last_screen = screen;
                }
            }
            SDL_Delay(8);
        }
        if (persistent_writes_enabled()) persistence_->save_config(flow_.config());
        return 0;
    }

private:

    void show_level_select_game_return() {
        platform_.fade_indexed(make_level_surface(content_.ui(), flow_), true, 36);
    }

    void show_level_select_exit() {
        skyroads::ProductUiSurface surface =
            make_level_exit_surface(
                content_.ui(), flow_, 0);
        platform_.present_indexed(
            surface.pixels, surface.palette);
        {
            std::uint64_t deadline = SDL_GetTicksNS();
            for (std::size_t time = 1; time <= 36; ++time) {
                deadline += UINT64_C(1000000000) /
                    skyroads::kProductLogicalTicksPerSecond;
                while (!platform_.quitting() &&
                       SDL_GetTicksNS() < deadline) {
                    platform_.pump_events();
                    SDL_Delay(1);
                }
                surface = make_level_exit_surface(
                    content_.ui(), flow_, time);
                platform_.present_indexed(
                    surface.pixels, surface.palette);
            }
        }
    }

    void show_level_select_entry() {
        skyroads::ProductUiSurface surface =
            make_main_menu_exit_surface(
                content_.ui(), content_.animation(), 0, 36);
        {
            std::uint64_t deadline = SDL_GetTicksNS();
            for (std::size_t time = 0; time <= 36; ++time) {
                surface = make_level_fade_surface(
                    content_.ui(), flow_, time, time == 36u);
                platform_.present_indexed(
                    surface.pixels, surface.palette);
                deadline += UINT64_C(1000000000) /
                    skyroads::kProductLogicalTicksPerSecond;
                while (!platform_.quitting() &&
                       SDL_GetTicksNS() < deadline) {
                    platform_.pump_events();
                    SDL_Delay(1);
                }
            }
        }
    }

    void show_main_menu_exit() {
        skyroads::ProductUiSurface surface =
            make_main_menu_exit_surface(
                content_.ui(), content_.animation(),
                flow_.main_menu_cursor(), 0);
        platform_.present_indexed(
            surface.pixels, surface.palette);
        {
            std::uint64_t deadline = SDL_GetTicksNS();
            for (std::size_t time = 1; time <= 36; ++time) {
                deadline += UINT64_C(1000000000) /
                    skyroads::kProductLogicalTicksPerSecond;
                while (!platform_.quitting() &&
                       SDL_GetTicksNS() < deadline) {
                    platform_.pump_events();
                    SDL_Delay(1);
                }
                surface = make_main_menu_exit_surface(
                    content_.ui(), content_.animation(),
                    flow_.main_menu_cursor(), time);
                platform_.present_indexed(
                    surface.pixels, surface.palette);
            }
        }
    }

    void show_main_menu_entry() {
        skyroads::ProductUiSurface surface =
            make_main_menu_fade_surface(
                content_.ui(), content_.animation(), 0);
        {
            std::uint64_t deadline = SDL_GetTicksNS();
            for (std::size_t time = 0; time <= 50; ++time) {
                surface = make_main_menu_fade_surface(
                    content_.ui(), content_.animation(), time);
                platform_.present_indexed(
                    surface.pixels, surface.palette);
                deadline += UINT64_C(1000000000) /
                    skyroads::kProductLogicalTicksPerSecond;
                while (!platform_.quitting() &&
                       SDL_GetTicksNS() < deadline) {
                    platform_.pump_events();
                    SDL_Delay(1);
                }
            }
        }
        surface = make_main_menu_surface(
            content_.ui(), content_.animation(),
            flow_.main_menu_cursor());
        platform_.present_indexed(
            surface.pixels, surface.palette);
    }

    bool wait_intro_ticks(
        const skyroads::ProductUiSurface& surface,
        uint16_t ticks) {
        const std::uint64_t duration =
            UINT64_C(1000000000) * ticks /
            skyroads::kProductLogicalTicksPerSecond;
        const std::uint64_t deadline =
            SDL_GetTicksNS() + duration;
        while (!platform_.quitting() &&
               SDL_GetTicksNS() < deadline) {
            platform_.present_indexed(
                surface.pixels, surface.palette);
            platform_.pump_events();
            if (platform_.input().consume_pressed(
                    ProductAction::Overlay)) {
                platform_.open_settings(&surface);
                continue;
            }
            if (platform_.input().consume_flow_input().pressed) {
                return true;
            }
            SDL_Delay(2);
        }
        return platform_.quitting();
    }

    bool leave_intro(
        const skyroads::ProductUiSurface& surface,
        bool skipped) {
        audio_.stop_intro_sample();
        // intro.c preserves the live animation/background framebuffer when
        // Esc is set and main_menu(draw=0) composites directly over it.
        // Only the uninterrupted intro takes the full palette fade-out.
        if (!skipped) {
            platform_.fade_indexed(surface, false, 36);
        }
        return skipped;
    }

    bool show_intro() {
        skyroads::ProductUiSurface surface =
            make_intro_animation_surface(
                content_.ui(), content_.animation());
        // intro.c uses FADE_TIME (36 timer ticks) here.
        platform_.fade_indexed(surface, true, 36);
        if (wait_intro_ticks(surface, 24)) {
            return leave_intro(surface, true);
        }
        audio_.play_intro_sample();
        if (wait_intro_ticks(surface, 64 - 18 - 9)) {
            return leave_intro(surface, true);
        }

        // The recovered source advances each of the 100 ANIM frames every
        // two 36 Hz timer ticks.  Patches paint into one persistent 320x200
        // canvas with a fixed VGA pitch.
        for (std::size_t frame_index = 0;
             frame_index < content_.animation().frames.size();
             ++frame_index) {
            const auto& animation_frame =
                content_.animation().frames[frame_index];
            // intro.c flattens only loaded pictures into ani[].  Authored
            // frame numbers with zero patches therefore consume no
            // FRAME_TIME interval.
            if (animation_frame.patches.empty()) continue;
            // intro.c waits for FRAME_TIME before drawing the first patch of
            // each new animation frame, including frame zero.
            if (wait_intro_ticks(surface, 2)) {
                return leave_intro(surface, true);
            }
            skyroads::paint_intro_animation_frame(
                surface.pixels.data(),
                surface.pixels.size(),
                animation_frame);
        }
        // intro.c leaves the restored background visible for 36*2 ticks
        // before beginning the scan-line logo flash.
        if (wait_intro_ticks(surface, 36 * 2)) {
            return leave_intro(surface, true);
        }

        // INTRO.LZS carries one flash and TITLES title/fade cards.  Keep the
        // target record order and a short 36 Hz fade/hold cadence; the
        // original scanline mix is deliberately represented as indexed
        // whole-frame fades at this portable presentation boundary.
        for (std::size_t stream = 1;
             stream < content_.ui().intro.size(); ++stream) {
            surface = make_intro_card_surface(
                content_.ui(), stream);
            platform_.fade_indexed(surface, true, 9);
            if (wait_intro_ticks(surface, 18)) {
                return leave_intro(surface, true);
            }
            platform_.fade_indexed(surface, false, 9);
        }
        audio_.stop_intro_sample();
        return platform_.quitting();
    }

    skyroads::ProductUiSurface surface_for_screen(
        skyroads::ProductFlowScreen screen) const {
        switch (screen) {
        case skyroads::ProductFlowScreen::MainMenu:
            return make_main_menu_surface(
                content_.ui(), content_.animation(),
                flow_.main_menu_cursor());
        case skyroads::ProductFlowScreen::Settings:
            return make_settings_surface(
                content_.ui(), flow_);
        case skyroads::ProductFlowScreen::Help:
            return make_help_surface(
                content_.ui(), flow_.help_page());
        case skyroads::ProductFlowScreen::LevelSelect:
            return make_level_surface(
                content_.ui(), flow_);
        default:
            throw std::logic_error(
                "product screen has no static menu surface");
        }
    }

    void apply_effects(
        const skyroads::ProductFlowEffects& effects) {
        for (const auto& effect : effects) {
            switch (effect.kind) {
            case skyroads::ProductFlowEffectKind::PlaySong: {
                trace_song("flow", effect.value);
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
                if (persistent_writes_enabled()) {
                    persistence_->save_config(flow_.config());
                }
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

    void show_order_screen() {
        if (order_screen_bytes_.empty()) return;
        skyroads::ProductUiSurface surface;
        const skyroads::PictureArchive archive =
            skyroads::decode_picture_archive(order_screen_bytes_);
        skyroads::product_ui_draw_archive(surface, archive, 0, false);
        platform_.fade_indexed(surface, true, 18);
        platform_.input().clear_edges();
        // order_info1(): xgetch() waits for any key.
        while (!platform_.quitting()) {
            platform_.pump_events();
            if (platform_.input().any_held_or_pressed()) break;
            platform_.present_indexed(surface.pixels, surface.palette);
            SDL_Delay(16);
        }
        platform_.fade_indexed(surface, false, 18);
        platform_.input().clear_edges();
    }

    enum class RoadEnd { Completed, Crashed, Restart, Quit };

    // What is being played: one of the game's 30 roads, or a pack map
    // (its own road, drawn with the art of one of the base game's worlds).
    struct RoadSource {
        std::uint32_t number = 1;       // 1-based: road 1..30, or position in the pack
        std::size_t scene_tag = 0;      // 0..29: the road (game) or the world's first road (pack)
        std::shared_ptr<const skyroads::DecodedRoadLevel> level;  // pack map; null = game road
        std::size_t world = 0;
        bool final_road = false;
        std::string map;                // pack map id; empty = game road
        std::string title;              // "Road 7" or the map's name
        // The map's own background (its world replaced); null = the game's art.
        std::shared_ptr<const skyroads::GameplayVisualAssets> visuals;

        bool pack() const { return level != nullptr; }
        // Stats key: "7" for a game road, the map id for a pack map.
        std::string stats_key() const { return pack() ? map : std::to_string(number); }
    };

    RoadSource game_road(std::size_t playable) const {
        RoadSource s;
        s.number = static_cast<std::uint32_t>(playable + 1u);
        s.scene_tag = playable;
        s.world = skyroads::product_world_for_level(playable);
        s.final_road = playable + 1u == skyroads::kPlayableLevelCount;
        s.title = "Road " + std::to_string(playable + 1u);
        return s;
    }

    RoadSource pack_map(std::size_t index) const {
        const skyroads::Pack& pack = *options_.pack;
        const skyroads::PackMap& map = pack.maps.at(index);
        RoadSource s;
        s.number = static_cast<std::uint32_t>(index + 1u);
        s.world = std::size_t(std::clamp(map.look.world, 0, skyroads::kPackWorlds - 1));
        s.scene_tag = pack_scene_tag(map.look.world);
        auto level = std::make_shared<skyroads::DecodedRoadLevel>();
        level->archive_index = index + 1u;
        level->config = map.road.config;
        level->palette = map.road.palette;
        level->rows = map.road.rows;
        s.level = std::move(level);
        s.final_road = index + 1u == pack.maps.size();
        s.map = map.id;
        s.title = map.name;
        const auto picture = options_.pack_pictures.find(map.id);
        if (picture != options_.pack_pictures.end()) {
            s.visuals = std::make_shared<const skyroads::GameplayVisualAssets>(
                content_.gameplay().visuals().with_world(s.world, picture->second));
        }
        return s;
    }

    // Ticks of the run so far (the observer sees every one).
    struct TickCount final : skyroads::ProductTickObserver {
        std::uint32_t count = 0;
        void on_tick(const skyroads::InputActions&, std::uint16_t, const skyroads::GameplayTickResult&) override {
            ++count;
        }
    };

    // The run timer at the top of the view: the time so far and the gap to
    // the ghost at the same point of the road (green ahead, red behind).
    class RunHud {
    public:
        void draw(std::uint32_t ticks, std::optional<std::int64_t> gap, int window_height) {
            const int s = std::max(1, window_height / 300);
            const std::string time = skyroads::RoadStats::format_ticks(ticks ? ticks : 1u);
            std::string delta;
            skyroads::Rgba colour = skyroads::rgb(0xf2f2ff);
            if (gap) {
                const double seconds = double(*gap) / skyroads::kGameTicksPerSecond;
                char text[24];
                std::snprintf(text, sizeof text, "%+.2f", seconds);
                delta = text;
                colour = *gap < 0 ? skyroads::rgb(0x6fff9a) : *gap > 0 ? skyroads::rgb(0xff6f6f)
                                                                       : skyroads::rgb(0xf2f2ff);
            }
            const int pad = 4 * s;
            const int gap_w = delta.empty() ? 0 : 8 * s + skyroads::UiCanvas::text_width("+00.00", s);
            const int w = pad * 2 + skyroads::UiCanvas::text_width("00:00.00", s) + gap_w;
            const int h = pad * 2 + 8 * s;
            if (canvas_.width() != w || canvas_.height() != h) canvas_.resize(w, h);
            canvas_.clear(skyroads::rgb(0x0b0d26));
            canvas_.frame({0, 0, w, h}, skyroads::rgb(0x3fd0ff, 120), std::max(1, s / 2));
            canvas_.text(pad, pad, time, skyroads::rgb(0xf2f2ff), s);
            if (!delta.empty()) {
                canvas_.text(w - pad - skyroads::UiCanvas::text_width(delta, s), pad, delta, colour, s);
            }
        }
        const skyroads::UiCanvas& canvas() const { return canvas_; }

    private:
        skyroads::UiCanvas canvas_;
    };

    // The ghost for a road: the run picked in the launcher for this road,
    // else your best run on this version of it.
    std::optional<skyroads::GhostRun> ghost_for(const RoadSource& source,
                                                const skyroads::DecodedRoadLevel& level) {
        const std::string slot = source.pack() ? source.map : skyroads::road_slot(source.number);
        if (options_.ghost && skyroads::run_slot(*options_.ghost) == slot) {
            if (auto ghost = skyroads::GhostRun::make(*options_.ghost, level)) return ghost;
        }
        if (persistence_->directory().empty()) return std::nullopt;
        try {
            auto best = skyroads::RunLibrary(persistence_->directory()).best(slot, skyroads::road_digest(level));
            if (!best) {
                SDL_Log("no ghost for %s: no best run of this road version", slot.c_str());
                return std::nullopt;
            }
            const std::uint32_t ticks = best->finish_ticks;
            auto ghost = skyroads::GhostRun::make(std::move(*best), level);
            if (ghost) SDL_Log("ghost: best run of %s (%u ticks)", slot.c_str(), unsigned(ticks));
            else SDL_Log("no ghost for %s: the best run does not reproduce", slot.c_str());
            return ghost;
        } catch (const std::exception& error) {
            SDL_Log("no ghost: %s", error.what());
        }
        return std::nullopt;
    }

    skyroads::DecodedRoadLevel level_of(const RoadSource& source) const {
        if (source.level) return *source.level;
        return content_.gameplay().roads().decode(
            skyroads::road_archive_index_for_playable(source.number - 1u));
    }

    // One road through the native RoadRun, frame by frame. Between frames
    // Esc opens the pause menu (the original aborted immediately).
    RoadEnd drive_road(const RoadSource& source, bool show_level_only,
                       skyroads::ProductRunResult& result,
                       std::optional<skyroads::RunRecord>& record) {
        platform_.input().clear_edges();
        gameplay_audio_.begin_level();
        input_.set_demo_mode(false);
        bridge_.has_state = false;
        skyroads::ProductRunRequest request;
        request.playable_level = source.scene_tag;
        request.show_level_only = show_level_only;
        request.adjust_jumps = true;  // sky2.c enables it globally
        request.control_device = gameplay_control_device();
        request.sound = gameplay_audio_.sound_gate();
        if (source.pack()) {
            request.road = source.level;
            request.world = source.world;
            request.final_road = source.final_road;
            request.visuals = source.visuals;
        }
        // Every real run is recorded (a demo's preview is not a run), and
        // raced against a ghost when there is one.
        skyroads::ProductTickObservers observers;
        std::optional<skyroads::RunRecorder> recorder;
        std::optional<skyroads::GhostRun> ghost;
        TickCount ticks;
        if (!show_level_only) {
            const skyroads::DecodedRoadLevel level = level_of(source);
            recorder.emplace(source.number, level, request.adjust_jumps, content_id_, source.map,
                             request.sound, options_.pack ? options_.pack->details.id : std::string());
            observers.add(&*recorder);
            ghost = ghost_for(source, level);
            if (ghost) observers.add(&*ghost);
            observers.add(&ticks);
            request.tick_observer = &observers;
        }
        skyroads::ProductRoadDriver driver(
            content_.gameplay(), request, input_, video_, gameplay_audio_);
        RunHud hud;
        auto update_hud = [&]() {
            const skyroads::Settings& e = platform_.settings();
            video_.set_ghost(ghost && e.ghost ? &*ghost : nullptr);
            if (show_level_only || !e.run_timer) {
                platform_.set_present_panel(nullptr, 0, 0);
                return;
            }
            std::optional<std::int64_t> gap;
            if (ghost && e.ghost) {
                gap = ghost->delta_ticks(ticks.count, driver.run().session().gameplay.position.x);
            }
            int width = 0;
            int height = 0;
            platform_.window_pixel_size(width, height);
            hud.draw(ticks.count, gap, height);
            platform_.set_present_panel(&hud.canvas(), (width - hud.canvas().width()) / 2,
                                        std::max(4, height / 90));
        };
        update_hud();
        driver.open();
        RoadEnd end = RoadEnd::Crashed;
        bool stopped = false;
        while (!platform_.quitting()) {
            update_hud();
            if (platform_.input().consume_pressed(ProductAction::Overlay)) platform_.open_settings();
            if (platform_.input().consume_pressed(ProductAction::Back)) {
                skyroads::MenuView menu;
                menu.set_title("PAUSED");
                menu.set_subtitle(source.title);
                menu.set_actions({"Resume", source.pack() ? "Restart map" : "Restart road", "Settings",
                                  source.pack() ? "Quit to the pack" : "Quit to roads"});
                const int choice = platform_.run_menu(menu, true, 2);
                if (choice == 1 || choice == 3) {
                    end = choice == 1 ? RoadEnd::Restart : RoadEnd::Quit;
                    stopped = true;
                    driver.abort();
                }
                if (platform_.quitting()) break;
                if (stopped) break;
            }
            if (!driver.frame(false)) break;
        }
        if (platform_.quitting()) driver.abort();
        if (!stopped && !platform_.quitting()) {
            update_hud();  // the final time stays up through the finish
            driver.close();
        }
        video_.set_ghost(nullptr);
        platform_.set_present_panel(nullptr, 0, 0);
        result = driver.result();
        record.reset();
        if (recorder) {
            recorder->finish(result.game.result);
            record = recorder->record();
        }
        video_.end_level();
        platform_.input().clear_edges();
        if (stopped) return end;
        if (platform_.quitting()) return RoadEnd::Quit;
        return result.game.result.exit == skyroads::GameplaySessionExit::RoadCompleted
            ? RoadEnd::Completed : RoadEnd::Crashed;
    }

    // What the finish changed in this installation's records.
    struct FinishRecords {
        std::uint32_t previous_best = 0;  // ticks; 0 = first finish
        bool new_best = false;
    };

    enum class ResultsChoice { Retry, Next, Back };

    // The launcher's road loop for a game: crash restarts the road, the
    // finish shows the results, Esc pauses. Runs are recorded; the fastest
    // finish of each road is kept automatically.
    int play_roads(std::size_t road) {
        apply_effects(flow_.restore_level_select(static_cast<uint16_t>(road - 1u)));
        auto confirm = [&]() {
            skyroads::ProductTickInput in;
            in.command = skyroads::ProductFlowInput::Confirm;
            in.pressed = true;
            apply_effects(flow_.input(in, next_random()));  // road music
        };
        // The level select's cursor onto a road (Up/Down as in the menu).
        auto select_road = [&](std::size_t target) {
            for (int step = 0; step < 64 && flow_.selected_level() != target; ++step) {
                skyroads::ProductTickInput move;
                move.command = flow_.selected_level() < target ? skyroads::ProductFlowInput::Down
                                                               : skyroads::ProductFlowInput::Up;
                move.pressed = true;
                apply_effects(flow_.input(move, next_random()));
            }
        };
        confirm();
        const bool keep_records = !options_.playtest && persistent_writes_enabled() &&
                                  !persistence_->directory().empty();
        while (!platform_.quitting()) {
            const std::size_t level = flow_.selected_level();
            const bool preview =
                demo_.active() && level >= static_cast<std::size_t>(demo_.full_roads);
            const RoadSource source = game_road(level);
            skyroads::ProductRunResult result;
            std::optional<skyroads::RunRecord> record;
            const RoadEnd end = drive_road(source, preview, result, record);
            if (end == RoadEnd::Restart) continue;  // music keeps playing
            const bool completed = end == RoadEnd::Completed;
            FinishRecords records;
            if (!preview && keep_records && end != RoadEnd::Quit) {
                records = keep_run(source, completed, result, record);
            }
            if (end == RoadEnd::Quit || preview) {
                if (preview) show_order_screen();
                apply_effects(flow_.finish_game(skyroads::ProductGameResult::Abort));
                break;
            }
            apply_effects(flow_.finish_game(product_game_result(result)));
            if (persistent_writes_enabled()) persistence_->save_config(flow_.config());
            if (!completed) continue;  // RestartPlayerLevel: same road, same song
            if (options_.playtest) break;
            if (!keep_records) record.reset();
            const ResultsChoice choice = show_results(source, result, records, record);
            // A finish moves the original's cursor on to the next road
            // (finish_game); Retry takes it back to the road just driven.
            if (choice == ResultsChoice::Retry) {
                select_road(level);
                confirm();
            } else if (choice == ResultsChoice::Next) {
                select_road(std::min<std::size_t>(level + 1u, skyroads::kPlayableLevelCount - 1u));
                confirm();
            } else {
                break;
            }
        }
        return 0;
    }

    // Starts road music the way the original level select does.
    void start_road_music() {
        apply_effects(flow_.restore_level_select(0));
        skyroads::ProductTickInput in;
        in.command = skyroads::ProductFlowInput::Confirm;
        in.pressed = true;
        apply_effects(flow_.input(in, next_random()));
    }

    // A pack, map after map from `first` (0-based): crash restarts the
    // map, the finish shows the results with Next map.
    int play_pack(std::size_t first) {
        const skyroads::Pack& pack = *options_.pack;
        if (pack.maps.empty()) return 0;
        start_road_music();
        const bool keep_records = !options_.playtest && persistent_writes_enabled() &&
                                  !persistence_->directory().empty();
        std::size_t index = std::min(first, pack.maps.size() - 1);
        while (!platform_.quitting()) {
            const RoadSource source = pack_map(index);
            skyroads::ProductRunResult result;
            std::optional<skyroads::RunRecord> record;
            const RoadEnd end = drive_road(source, false, result, record);
            if (end == RoadEnd::Restart) continue;
            if (end == RoadEnd::Quit) break;
            const bool completed = end == RoadEnd::Completed;
            FinishRecords records;
            if (keep_records) records = keep_run(source, completed, result, record);
            if (!completed) continue;  // a crash restarts the map
            if (options_.playtest) break;
            if (!keep_records) record.reset();
            const ResultsChoice choice = show_results(source, result, records, record);
            if (choice == ResultsChoice::Next) ++index;
            else if (choice != ResultsChoice::Retry) break;
        }
        return 0;
    }

    // The replay player: the recorded run in the full gameplay view
    // (faithful or enhanced, as set), with pause, 0.25x-4x, seeking and
    // single steps. Esc leaves.
    void watch_replay(const skyroads::RunRecord& run, const RoadSource& source) {
        const std::size_t playable = source.scene_tag;
        const std::size_t archive = source.pack() ? 0u : skyroads::road_archive_index_for_playable(playable);
        const std::size_t world = source.world;
        const skyroads::ProductResources& resources = content_.gameplay();
        const skyroads::DecodedRoadLevel level = level_of(source);
        const skyroads::RunCheck check = skyroads::check_run(run, level);
        if (!check.ok) {
            SDL_Log("replay not shown: %s (tick %u)", check.problem.c_str(), unsigned(check.tick));
            return;
        }
        skyroads::ReplayPlayback playback(run, level);
        if (options_.replay_at >= 0.0) {
            // --replay-at: open paused at that moment (inspecting a frame).
            playback.set_paused(true);
            playback.seek(options_.replay_at * skyroads::kGameTicksPerSecond);
        }
        const skyroads::GameplayVisualAssets& art = source.visuals ? *source.visuals : resources.visuals();
        auto begin = [&]() {
            video_.begin_level(playable, archive, world, level, resources.trek(), art,
                               art.base_frame(world), art.palette(level.palette, world));
        };

        std::string title = source.title;
        std::string outcome = "Crashed";
        if (run.completed()) {
            outcome = "Finished " + skyroads::RoadStats::format_ticks(run.finish_ticks);
        } else if (run.exit == skyroads::RunExit::Aborted) {
            outcome = "Stopped";
        }

        skyroads::ReplayBar bar;
        skyroads::UiCanvas canvas;
        platform_.input().clear_edges();
        platform_.set_ui_capture(true);
        // A finger works like a held mouse button here, so it can drag along
        // the seek bar.
        platform_.set_touch_pointer_mode(true);
        video_.set_menu_button(false);
        bool seeking = false;  // a press that began on the seek bar is held
        (void)platform_.take_ui_events();
        std::uint64_t last = SDL_GetTicksNS();
        std::uint64_t last_input = last;
        bool done = false;
        gameplay_audio_.begin_level();
        double audio_seconds = 0.0;
        while (!done && !platform_.quitting()) {
            platform_.pump_events();
            int width = 0;
            int height = 0;
            platform_.window_pixel_size(width, height);
            const float density = platform_.window_pixel_density();
            const int margin = std::max(8, height / 60);
            // In proportion to the window; never narrower than its rows.
            const int bar_scale = skyroads::ReplayBar::scale_for(height);
            bar.set_touch(platform_.touch_input(), int(platform_.touch_target_points() * density));
            const int bw = std::min(width - 2 * margin, std::max(width * 7 / 10, bar.min_width(bar_scale)));
            const int bh = bar.height_for(bar_scale);
            const int bx = (width - bw) / 2;
            const int by = height - bh - margin;
            const double tick_seconds = 1.0 / skyroads::kGameTicksPerSecond;
            using Hit = skyroads::ReplayBarHit::Kind;
            auto act = [&](Hit kind, double fraction) {
                switch (kind) {
                case Hit::PlayPause: playback.toggle_pause(); break;
                case Hit::Seek: playback.seek(fraction * playback.length()); break;
                case Hit::Slower: playback.slower(); break;
                case Hit::Faster: playback.faster(); break;
                case Hit::Close: done = true; break;
                case Hit::StepBack: playback.step(-1); break;
                case Hit::StepForward: playback.step(1); break;
                case Hit::None: break;
                }
            };
            for (const auto& e : platform_.take_ui_events()) {
                last_input = SDL_GetTicksNS();
                const float x = e.x * density - float(bx), y = e.y * density - float(by);
                if (e.kind == UiEvent::Kind::Click && e.code == SDL_BUTTON_LEFT) {
                    const skyroads::ReplayBarHit hit = bar.hit(x, y);
                    seeking = hit.kind == Hit::Seek;
                    act(hit.kind, hit.fraction);
                } else if (e.kind == UiEvent::Kind::Motion && e.code == SDL_BUTTON_LEFT && seeking) {
                    // Dragging along the bar scrubs through the run.
                    act(Hit::Seek, bar.seek_fraction(x));
                } else if (e.kind == UiEvent::Kind::Release) {
                    seeking = false;
                }
            }
            auto pressed = [&](ProductAction a) {
                if (!platform_.input().consume_pressed(a)) return false;
                last_input = SDL_GetTicksNS();
                return true;
            };
            if (pressed(ProductAction::Back)) done = true;
            // Both are consumed, so a held pair toggles once.
            const bool confirm = pressed(ProductAction::Confirm);
            const bool jump = pressed(ProductAction::Jump);
            if (confirm || jump) playback.toggle_pause();
            const double seek_ticks = 5.0 * skyroads::kGameTicksPerSecond;
            if (pressed(ProductAction::Left)) {
                if (playback.paused()) playback.step(-1);
                else playback.seek(playback.position() - seek_ticks);
            }
            if (pressed(ProductAction::Right)) {
                if (playback.paused()) playback.step(1);
                else playback.seek(playback.position() + seek_ticks);
            }
            if (pressed(ProductAction::Up)) playback.faster();
            if (pressed(ProductAction::Down)) playback.slower();
            if (pressed(ProductAction::Overlay)) {
                platform_.open_settings();
                platform_.set_ui_capture(true);
                last = SDL_GetTicksNS();
            }
            if (done) break;

            const std::uint64_t now = SDL_GetTicksNS();
            const double elapsed = double(now - last) / 1e9;
            playback.advance(elapsed);
            last = now;
            playback.sync([&](const skyroads::GameplayState& state, bool sticky, bool fresh,
                              skyroads::ReplayFrame frame) {
                skyroads::show_view_state(video_, begin, state, sticky, fresh, frame);
            });
            // Sound effects of the ticks just played, as in a run. The sound
            // timeline runs in real time (a stall does not queue a burst);
            // a seek plays none.
            audio_seconds = std::min(audio_seconds + elapsed, 0.25);
            const auto audio_ticks = std::uint32_t(audio_seconds * skyroads::kGameTicksPerSecond);
            if (audio_ticks > 0) {
                audio_seconds -= double(audio_ticks) / skyroads::kGameTicksPerSecond;
                gameplay_audio_.advance_by(audio_ticks);
            }
            for (const skyroads::GameplaySfxEmission& e : playback.take_sfx()) gameplay_audio_.emit_sfx(e);

            // The bar hides while playing untouched.
            const bool show_bar = playback.paused() || now - last_input < UINT64_C(3000000000);
            if (show_bar) {
                if (canvas.width() != bw || canvas.height() != bh) canvas.resize(bw, bh);
                skyroads::ReplayBarState st;
                st.title = title;
                st.seconds = playback.position() * tick_seconds;
                st.length = playback.length() * tick_seconds;
                st.paused = playback.paused();
                st.ended = playback.at_end();
                char speed[16];
                std::snprintf(speed, sizeof speed, "%gx", playback.speed());
                st.speed = speed;
                st.outcome = outcome;
                bar.draw(canvas, {0, 0, bw, bh}, st, bar_scale);
                platform_.set_present_panel(&canvas, bx, by);
            }
            video_.present_frame(playback.alpha());
            platform_.set_present_panel(nullptr, 0, 0);
            // --capture-frame: done once the platform has saved the frame.
            if (!options_.capture_frame.empty() && platform_.capture_written()) break;

            // Pace as driving does (presentation may not wait for vsync): the
            // frame rate limit, the display's rate by default. Paused or at
            // the end and untouched, nothing moves: 30 frames a second.
            const bool still = (playback.paused() || playback.at_end()) && now - last_input > UINT64_C(500000000);
            const double limit = skyroads::frame_limit_hz(platform_.settings().frame_limit,
                                                          platform_.display_refresh_hz());
            const double hz = still ? 30.0 : limit <= 0.0 ? 1000.0 : std::max(30.0, limit);
            const std::uint64_t frame_ns = std::uint64_t(1e9 / hz);
            const std::uint64_t spent = SDL_GetTicksNS() - now;
            if (spent < frame_ns) SDL_DelayNS(frame_ns - spent);
        }
        platform_.set_touch_pointer_mode(false);
        video_.set_menu_button(true);
        platform_.set_ui_capture(false);
        platform_.input().clear_edges();
        video_.end_level();
        platform_.resync_frame_clock();
    }


    // Stats and replays for one finished or crashed run.
    FinishRecords keep_run(const RoadSource& source, bool completed,
                           const skyroads::ProductRunResult& result,
                           const std::optional<skyroads::RunRecord>& record) {
        FinishRecords out;
        const std::filesystem::path dir = persistence_->directory();
        try {
            skyroads::RoadStats stats(dir / "stats.json");
            if (!stats.load_problem().empty()) SDL_Log("%s", stats.load_problem().c_str());
            const std::uint64_t digest = skyroads::road_digest(level_of(source));
            out.previous_best = stats.road(source.stats_key(), digest).best_ticks;
            out.new_best = stats.record(source.stats_key(), completed, result.game.session.physics_ticks, digest);
            stats.save();
        } catch (const std::exception& error) {
            SDL_Log("road stats not saved: %s", error.what());
        }
        if (record) {
            try {
                skyroads::RunLibrary runs(dir);
                runs.add_recent(*record);
                if (runs.offer_best(*record)) {
                    SDL_Log("best run of %s kept (%u ticks)", skyroads::run_slot(*record).c_str(),
                            unsigned(record->finish_ticks));
                }
            } catch (const std::exception& error) {
                SDL_Log("replay not saved: %s", error.what());
            }
        }
        return out;
    }

    ResultsChoice show_results(const RoadSource& source, const skyroads::ProductRunResult& result,
                               const FinishRecords& records,
                               const std::optional<skyroads::RunRecord>& record) {
        const std::uint32_t ticks = result.game.session.physics_ticks;
        skyroads::MenuView menu;
        if (source.pack()) menu.set_title(source.final_road ? "PACK COMPLETED" : "MAP COMPLETED");
        else menu.set_title(source.final_road ? "THE END" : "ROAD COMPLETED");
        menu.set_subtitle(source.title);
        if (records.new_best) {
            menu.set_highlight(records.previous_best ? "New best time!" : "First finish!");
        }
        std::vector<skyroads::MenuLine> lines;
        lines.push_back({"Time", skyroads::RoadStats::format_ticks(ticks), skyroads::rgb(0x6fff9a)});
        if (records.previous_best && !records.new_best) {
            const std::uint32_t best = records.previous_best;
            const double delta = (double(ticks) - double(best)) / skyroads::kGameTicksPerSecond;
            char text[32];
            std::snprintf(text, sizeof text, "+%.2f s", delta);
            lines.push_back({"Best", skyroads::RoadStats::format_ticks(best), skyroads::rgb(0x9ea3d6)});
            lines.push_back({"Behind best", text, skyroads::rgb(0xffc24f)});
        }
        const auto& state = result.game.session.gameplay;
        lines.push_back({"Fuel left", std::to_string(state.fuel * 100u / skyroads::kMaxFuel) + "%",
                         skyroads::rgb(0xf2f2ff)});
        lines.push_back({"Oxygen left", std::to_string(state.oxygen * 100u / skyroads::kMaxOxy) + "%",
                         skyroads::rgb(0xf2f2ff)});
        menu.set_lines(std::move(lines));

        enum class Item { Retry, Next, Watch, Save, Back };
        std::vector<Item> items = {Item::Retry};
        if (!source.final_road) items.push_back(Item::Next);
        if (record) items.push_back(Item::Watch);
        if (record) items.push_back(Item::Save);
        items.push_back(Item::Back);
        bool saved = false;
        for (;;) {
            std::vector<std::string> labels;
            for (Item item : items) {
                switch (item) {
                case Item::Retry: labels.push_back("Retry"); break;
                case Item::Next: labels.push_back(source.pack() ? "Next map" : "Next road"); break;
                case Item::Watch: labels.push_back("Watch replay"); break;
                case Item::Save: labels.push_back(saved ? "Replay saved" : "Save replay"); break;
                case Item::Back: labels.push_back(source.pack() ? "Back to the pack" : "Back to roads"); break;
                }
            }
            menu.set_actions(std::move(labels));
            const int choice = platform_.run_menu(menu, false);
            if (choice < 0 || platform_.quitting()) return ResultsChoice::Back;
            switch (items[std::size_t(choice)]) {
            case Item::Retry: return ResultsChoice::Retry;
            case Item::Next: return ResultsChoice::Next;
            case Item::Back: return ResultsChoice::Back;
            case Item::Watch:
                watch_replay(*record, source);
                menu.set_cursor(std::size_t(choice));
                break;
            case Item::Save:
                if (!saved) {
                    try {
                        const auto file = skyroads::RunLibrary(persistence_->directory()).save(*record);
                        SDL_Log("replay saved: %s", file.string().c_str());
                        saved = true;
                    } catch (const std::exception& error) {
                        SDL_Log("replay not saved: %s", error.what());
                    }
                }
                menu.set_cursor(std::size_t(choice));
                break;
            }
        }
    }

    // One road of the original menus (attract demo, level select, smoke)
    // through the native RoadRun. Esc ends the road at once, as in the
    // original; there is no pause menu here. A player road is recorded
    // into `record` when it is given.
    skyroads::ProductRunResult run_road(
        bool attract, std::size_t playable_level, std::uint64_t maximum_frames,
        bool show_level_only = false, std::optional<skyroads::RunRecord>* record = nullptr) {
        platform_.input().clear_edges();
        gameplay_audio_.begin_level();
        input_.set_demo_mode(attract);
        bridge_.has_state = false;
        skyroads::ProductRunRequest request;
        request.playable_level = playable_level;
        request.attract = attract;
        request.show_level_only = show_level_only;
        request.maximum_displayed_frames = maximum_frames;
        // sky2.c enables the original mid-air jump correction globally.
        request.adjust_jumps = true;
        request.control_device = attract ? skyroads::GameplayControlDevice::Demo
                                         : gameplay_control_device();
        request.sound = gameplay_audio_.sound_gate();
        std::optional<skyroads::RunRecorder> recorder;
        if (record != nullptr && !attract && !show_level_only) {
            recorder.emplace(static_cast<std::uint32_t>(playable_level + 1u),
                             level_of(game_road(playable_level)), request.adjust_jumps, content_id_,
                             std::string(), request.sound);
            request.tick_observer = &*recorder;
        }
        skyroads::ProductRoadDriver driver(content_.gameplay(), request, input_, video_,
                                           gameplay_audio_);
        driver.open();
        for (;;) {
            if (platform_.input().consume_pressed(ProductAction::Overlay)) platform_.open_settings();
            const std::uint64_t shown = driver.run().displayed_frames();
            const bool escape = shown >= maximum_frames || input_.escape_requested(shown);
            if (!driver.frame(escape)) break;
        }
        driver.close();
        const skyroads::ProductRunResult result = driver.result();
        if (recorder) {
            recorder->finish(result.game.result);
            *record = recorder->record();
        }
        video_.end_level();
        platform_.input().clear_edges();
        return result;
    }

    skyroads::GameplayControlDevice
    gameplay_control_device() const {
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

    void settings_changed() {
        audio_.apply_settings(settings_);
    }

    bool persistent_writes_enabled() const {
        return options_.smoke_frames == 0
            ;
    }

    // sky2.c rnd(): one timer-noise byte per road-music pick.
    uint16_t next_random() { return timer_noise_.next(); }

    static std::uint64_t timer_noise_seed(bool fixed) {
        if (fixed) return UINT64_C(0x534B5952);  // smoke runs repeat exactly
        std::uint64_t seed = SDL_GetPerformanceCounter();
        try {
            std::random_device device;
            seed ^= (std::uint64_t(device()) << 32) ^ device();
        } catch (const std::exception&) {
        }
        return seed;
    }

    int run_smoke() {
        trace("smoke-begin");
        if (content_.animation().frames.size() != 100u ||
            content_.animation().patch_count() != 221u) {
            throw std::runtime_error(
                "intro animation smoke shape differs");
        }
        skyroads::ProductUiSurface intro =
            make_intro_animation_surface(
                content_.ui(), content_.animation());
        for (const auto& frame : content_.animation().frames) {
            skyroads::paint_intro_animation_frame(
                intro.pixels.data(), intro.pixels.size(), frame);
        }
        trace("smoke-intro-painted");
        audio_.play_intro_sample();
        const auto music_result = audio_.start_song(1);
        trace("smoke-music-started");
        if (music_result !=
            skyroads::ProductMusicSubmitResult::Accepted) {
            throw std::runtime_error(
                "smoke music command was rejected");
        }
        constexpr std::uint64_t attract_frames = 8;
        const skyroads::ProductRunResult attract =
            run_road(true, 0, attract_frames);
        trace("smoke-attract-done");
        const skyroads::ProductRunResult player =
            run_road(
                false, options_.smoke_level,
                options_.smoke_frames);
        trace("smoke-player-done");
        video_.smoke_draw_both_paths();
        trace("smoke-draws-one");
        platform_.smoke_recreate_context();
        trace("smoke-context-recreated");
        if (audio_.suspension_transitions() != 2 ||
            audio_.suspended()) {
            throw std::runtime_error(
                "background/foreground audio lifecycle differs");
        }
        video_.smoke_draw_both_paths();
        trace("smoke-draws-two");

        // One tick per displayed frame.
        const std::uint64_t expected_attract_ticks = attract_frames;
        if (attract.archive_index != 0 ||
            attract.world != 0 ||
            attract.simulation_ticks != expected_attract_ticks) {
            throw std::runtime_error(
                "deterministic attract smoke differs: archive=" +
                std::to_string(attract.archive_index) +
                " world=" + std::to_string(attract.world) +
                " ticks=" +
                std::to_string(attract.simulation_ticks) +
                " expected_ticks=" +
                std::to_string(expected_attract_ticks));
        }
        if (player.archive_index !=
                options_.smoke_level + 1u ||
            player.displayed_frames != options_.smoke_frames) {
            throw std::runtime_error(
                "deterministic player smoke differs");
        }
        if (audio_.enabled()) {
            const std::uint64_t deadline =
                SDL_GetTicksNS() + UINT64_C(500000000);
            while ((audio_.render_batches() == 0 ||
                    audio_.intro_frames_rendered() == 0) &&
                   !audio_.callback_failed() &&
                   SDL_GetTicksNS() < deadline) {
                platform_.pump_events();
                SDL_Delay(2);
            }
            trace("smoke-audio-checked");
            if (audio_.callback_failed()) {
                throw std::runtime_error(
                    "SDL audio stream callback failed");
            }
            if (audio_.render_batches() == 0) {
                throw std::runtime_error(
                    "SDL audio callback was not requested");
            }
            if (audio_.intro_frames_rendered() == 0) {
                throw std::runtime_error(
                    "intro PCM did not reach the SDL audio callback");
            }
        }
        audio_.stop_intro_sample();
        trace("smoke-before-record");
        std::cout
            << "SKYROADS_SDL_SMOKE_V1"
            << " level=" << (options_.smoke_level + 1u)
            << " archive=" << player.archive_index
            << " frames=" << player.displayed_frames
            << " ticks=" << player.simulation_ticks
            << " attract_archive=" << attract.archive_index
            << " attract_ticks=" << attract.simulation_ticks
            << " draws=faithful+enhanced"
            << " context_generations="
            << platform_.context_generation()
            << " audio="
            << (audio_.enabled() ? "stream" : "disabled")
            << " assets=27"
            << std::endl;
        trace("smoke-after-record");
        return 0;
    }

    ProductOptions options_;
    ProductPersistence* persistence_;
    ProductContent content_;
    skyroads::Settings& settings_;
    ProductPlatform& platform_;
    SessionHooks* hooks_;
    skyroads::DemoGating demo_;
    std::vector<uint8_t> order_screen_bytes_;
    std::string content_id_;
    GameplayBridgeState bridge_;
    SdlGameplayInput input_;
    SdlGameplayVideo video_;
    SdlAudioOutput audio_;
    SdlGameplayAudio gameplay_audio_;
    skyroads::ProductFlow flow_;
    skyroads::ProductTimerNoise timer_noise_{timer_noise_seed(options_.smoke_frames != 0)};
    bool main_menu_entry_pending_ = false;
    bool level_select_entry_pending_ = false;
    bool level_select_game_return_pending_ = false;
};

} // namespace shell
