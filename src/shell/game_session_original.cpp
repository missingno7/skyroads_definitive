// The original game's own flow: the intro, the menus, the road select and
// the attract demo, as ProductFlow steps through them.
#include "game_session.hpp"

#include <SDL3/SDL.h>

#include <limits>
#include <stdexcept>

#include "gameplay_session.hpp"
#include "intro_animation.hpp"
#include "menu_view.hpp"
#include "original_menus.hpp"
#include "overlay_menus.hpp"
#include "picture_archive.hpp"
#include "product_input.hpp"
#include "product_platform.hpp"
#include "product_ui.hpp"
#include "replay.hpp"
#include "road_run.hpp"
#include "settings.hpp"

namespace shell {

namespace {

using skyroads::ProductAction;

} // namespace

int GameSession::play_original_game() {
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
            const bool keep_records = !preview && !request_.playtest &&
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
            open_settings(platform_, settings_, &surface);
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
                platform_.settings_changed();
            }
            has_last_screen = flow_.screen() == screen;
            if (has_last_screen) {
                last_screen = screen;
            }
        }
        SDL_Delay(8);
    }
    persistence_->save_config(flow_.config());
    return 0;
}

void GameSession::show_level_select_game_return() {
    platform_.fade_indexed(make_level_surface(content_.ui(), flow_), true, 36);
}

void GameSession::show_level_select_exit() {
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

void GameSession::show_level_select_entry() {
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

void GameSession::show_main_menu_exit() {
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

void GameSession::show_main_menu_entry() {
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

bool GameSession::wait_intro_ticks(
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
            open_settings(platform_, settings_, &surface);
            continue;
        }
        if (platform_.input().consume_flow_input().pressed) {
            return true;
        }
        SDL_Delay(2);
    }
    return platform_.quitting();
}

bool GameSession::leave_intro(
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

bool GameSession::show_intro() {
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

skyroads::ProductUiSurface GameSession::surface_for_screen(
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

void GameSession::show_order_screen() {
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

skyroads::ProductRunResult GameSession::run_road(
    bool attract, std::size_t playable_level, std::uint64_t maximum_frames,
    bool show_level_only, std::optional<skyroads::RunRecord>* record) {
    platform_.input().clear_edges();
    gameplay_audio_.begin_level();
    input_.set_demo_mode(attract);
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
    bool leave = false;
    for (;;) {
        if (platform_.input().consume_pressed(ProductAction::Overlay)) {
            if (platform_.touch_input() && !attract) {
                // A finger has no Esc: its on-screen button asks, and
                // leaving is what Esc does in the original.
                skyroads::MenuView menu;
                menu.set_title("PAUSED");
                menu.set_actions({"Resume", "Settings", "Leave the road"});
                leave = run_menu(platform_, settings_, menu, true, 1) == 2;
            } else {
                open_settings(platform_, settings_);
            }
        }
        const std::uint64_t shown = driver.run().displayed_frames();
        const bool escape = leave || shown >= maximum_frames || input_.escape_requested(shown);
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

} // namespace shell
