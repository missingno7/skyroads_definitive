// SkyRoads faithful gameplay product parent.
//
// This is the clean semantic owner of target 1010:2B3D..2CCC (`game`).
// It composes GameplaySession with the dashboard/background, opening frame,
// palette, page-normalization, and completion-screen lifecycle; timers,
// keys, display and sound are the host's.
#pragma once

#include <cstdint>
#include <utility>

#include "gameplay_session.hpp"

namespace skyroads {

enum class GameplayVideoMode : uint8_t {
    VgaLinear,
    EgaPlanar,
};

enum class GameplayBackgroundTarget : uint8_t {
    Primary,
    Secondary,
};

enum class GameplayPaletteTransition : uint8_t {
    FadeIn,
    FadeOut,
};

enum class GameplayCompletionMessage : uint8_t {
    RoadCompleted,
    TheEnd,
};

// Values cached by the target HUD renderer.  game() resets these before the
// dashboard is restored so the first display_controls call redraws every
// changed gauge and the jump-adjust indicator.
struct GameplayDashboardReset {
    uint16_t speed = 0;
    uint16_t oxygen = 0;
    uint16_t fuel = 0;
    uint16_t distance = 0;
    uint16_t adjusting = UINT16_C(0xFFFF);
    uint16_t warning_blink = 0;
};

struct GameplayGravityIndicator {
    uint16_t x = 96;
    uint16_t y = 156;
    uint16_t value = 0;
    uint16_t digits = 4;
};

struct GameplayBackgroundRestore {
    GameplayVideoMode video_mode = GameplayVideoMode::VgaLinear;
    GameplayBackgroundTarget target =
        GameplayBackgroundTarget::Primary;
    uint16_t x = 0;
    uint16_t y = 138;
    uint16_t width = 320;
    uint16_t height = 62;
};

struct GameplayOpeningShip {
    uint16_t screen_x = 256;
    uint16_t screen_y = 24;
    uint16_t screen_z = 80;
    uint16_t sprite_index = 0;
    bool inside_tunnel = true;
    uint16_t surface_relative_height = 0;
    GameplayVideoMode video_mode = GameplayVideoMode::VgaLinear;
};

struct GameplayCompletionDisplay {
    GameplayCompletionMessage message =
        GameplayCompletionMessage::RoadCompleted;
    uint16_t x = 104;
    uint16_t y = 80;
    uint16_t color = 99;
};

struct GameplayGameRequest {
    bool final_road = false;
    GameplayVideoMode video_mode = GameplayVideoMode::VgaLinear;
    GameplayControlDevice control_device =
        GameplayControlDevice::Keyboard;
    GameplaySessionEntryWords entry_words{};
    // Demo editions: play the road as a timed, uncontrolled preview.
    bool show_level_only = false;
};

struct GameplayGameOutcome {
    GameplaySession session{};
    GameplaySessionResult result{};
};

inline constexpr uint16_t kGameplayScreenCenter = 256;
inline constexpr uint16_t kGameplayOpeningRoadY = 24;
inline constexpr uint16_t kGameplayOpeningScreenZ = 80;
inline constexpr uint16_t kGameplayExplosionImageCount = 14;
inline constexpr uint16_t kGameplayPaletteFadeTicks = 36;
inline constexpr uint16_t kGameplayCompletionDelayTicks = 27;
inline constexpr uint16_t kGameplayDashboardY = 138;
inline constexpr uint16_t kGameplayScreenWidth = 320;
inline constexpr uint16_t kGameplayScreenHeight = 200;
inline constexpr uint16_t kGameplayCompletionY = 80;
inline constexpr uint16_t kGameplayCompletionColor = 99;

inline constexpr GameplayDashboardReset
gameplay_dashboard_reset() {
    return {};
}

inline constexpr GameplayBackgroundRestore
gameplay_background_restore(
    GameplayVideoMode mode,
    GameplayBackgroundTarget target) {
    return {
        mode,
        target,
        0,
        mode == GameplayVideoMode::VgaLinear
            ? kGameplayDashboardY
            : uint16_t{0},
        kGameplayScreenWidth,
        mode == GameplayVideoMode::VgaLinear
            ? static_cast<uint16_t>(
                  kGameplayScreenHeight - kGameplayDashboardY)
            : kGameplayScreenHeight,
    };
}

// The target evaluates (gravity - 3) * 100 as 16-bit arithmetic.
inline constexpr uint16_t gameplay_gravity_indicator_value(
    uint16_t gravity) {
    return static_cast<uint16_t>(
        static_cast<uint16_t>(gravity - uint16_t{3}) *
        uint16_t{100});
}

// The opening car is the first normal (non-explosion) image for the selected
// turn and jump poses: 14 + 3 * (turn * 3 + jump).
inline constexpr uint16_t gameplay_opening_sprite_index(
    uint16_t turn_pose, uint16_t jump_pose) {
    return static_cast<uint16_t>(
        kGameplayExplosionImageCount +
        static_cast<uint16_t>(
            uint16_t{3} *
            static_cast<uint16_t>(
                static_cast<uint16_t>(
                    uint16_t{3} * turn_pose) +
                jump_pose)));
}

inline constexpr GameplayCompletionDisplay
gameplay_completion_display(bool final_road) {
    return {
        final_road
            ? GameplayCompletionMessage::TheEnd
            : GameplayCompletionMessage::RoadCompleted,
        static_cast<uint16_t>(final_road ? 132 : 104),
        kGameplayCompletionY,
        kGameplayCompletionColor,
    };
}

// The original English source and the recorded executable framebuffer both
// use an uppercase C in "Completed".
//
// What the original does with it: after the road-end frames game() calls
// ega_init() (a no-op in mode 13h) and text(), which draws the message over
// the last gameplay frame at gameplay_completion_display()'s place and
// colour, eight pixels per character, in the BIOS 8x8 font;
// miscasm.asm:putv_char writes the set bits only, so the frame shows
// through. It stays for the completion delay. SkyRoads Definitive passes
// the message to its video adapter and does not draw it: by decision, as
// its own results follow (docs/accuracy/README.md, "Intentional
// deviations").
inline constexpr const char* gameplay_completion_text(
    GameplayCompletionMessage message) {
    return message == GameplayCompletionMessage::TheEnd
        ? "The End"
        : "Road Completed";
}

// The ship game() draws over the whole road before the fade-in: centred,
// standing, inside the start tunnel. The poses come from the host's
// jump_car(0, ground) and turn_car(0x8000), in that order.
inline GameplayOpeningShip gameplay_opening_ship(
    uint16_t turn_pose, uint16_t jump_pose, GameplayVideoMode video_mode) {
    return {
        kGameplayScreenCenter,
        kGameplayOpeningRoadY,
        kGameplayOpeningScreenZ,
        gameplay_opening_sprite_index(turn_pose, jump_pose),
        true,
        0,
        video_mode,
    };
}

// Isolated product parent.  SessionRunner receives the initialized session
// and returns its typed result.  Keeping this overload public makes the shell
// independently testable without faking physics, timers, or a renderer.
//
// Host is the explicit platform/presentation seam:
//   begin_game_scratch()
//   install_game_input()
//   reset_gameplay_dashboard(GameplayDashboardReset)
//   reset_gameplay_video_page()
//   restore_game_background(GameplayBackgroundRestore)
//   draw_gravity_indicator(GameplayGravityIndicator)
//   select_jump_pose(vertical_velocity, height) -> uint16_t
//   select_turn_pose(cross_road_coordinate) -> uint16_t
//   draw_opening_ship(GameplayOpeningShip)
//   fade_game_palette(transition, ticks)
//   current_gameplay_video_page() -> uint16_t
//   set_gameplay_video_page(uint16_t)
//   switch_pages()
//   initialize_completion_screen()
//   draw_completion_message(GameplayCompletionDisplay)
//   delay_ticks(uint16_t)
//   uninstall_game_input()
template <typename Host, typename SessionRunner>
inline GameplayGameOutcome run_gameplay_game_parent(
    const GameplayGameRequest& request,
    const GameplayConfig& config,
    Host& host,
    SessionRunner&& run_session) {
    GameplayGameOutcome outcome;

    // The DOS target derives a paragraph-aligned Tmpheap segment here.
    // Native products expose only the lifetime, never that representation.
    host.begin_game_scratch();
    host.install_game_input();

    host.reset_gameplay_dashboard(gameplay_dashboard_reset());
    host.reset_gameplay_video_page();

    host.restore_game_background(gameplay_background_restore(
        request.video_mode,
        GameplayBackgroundTarget::Primary));
    if (request.video_mode == GameplayVideoMode::EgaPlanar) {
        host.restore_game_background(gameplay_background_restore(
            request.video_mode,
            GameplayBackgroundTarget::Secondary));
    }

    host.draw_gravity_indicator({
        96,
        156,
        gameplay_gravity_indicator_value(config.gravity),
        4,
    });

    // QuickC evaluates jump_car before turn_car in this expression; retaining
    // that order matters to an adapter whose pose selection is stateful.
    const uint16_t jump_pose =
        host.select_jump_pose(0, kGameplayGround);
    const uint16_t turn_pose =
        host.select_turn_pose(UINT16_C(0x8000));
    host.draw_opening_ship(
        gameplay_opening_ship(turn_pose, jump_pose, request.video_mode));

    host.fade_game_palette(
        GameplayPaletteTransition::FadeIn,
        kGameplayPaletteFadeTicks);

    outcome.session = initialize_gameplay_session(
        config, request.entry_words);
    outcome.result = std::forward<SessionRunner>(
        run_session)(outcome.session);

    // display() renders into the hidden page and owns the page toggle.  game()
    // normalizes any nonzero page before drawing post-session screens.
    if (host.current_gameplay_video_page() != 0) {
        host.set_gameplay_video_page(0);
        host.switch_pages();
    }

    if (outcome.result.target_return_value() ==
        static_cast<uint16_t>(CrashType::None)) {
        host.initialize_completion_screen();
        host.draw_completion_message(
            gameplay_completion_display(request.final_road));
        host.delay_ticks(kGameplayCompletionDelayTicks);
    }

    host.fade_game_palette(
        GameplayPaletteTransition::FadeOut,
        kGameplayPaletteFadeTicks);
    host.uninstall_game_input();
    return outcome;
}

// Complete product composition: the shell above owns lifecycle and calls the
// already-authored blocking gameplay session for controls, ticks, road-end,
// display, page switches, and ordered SFX.
template <typename Host, typename ReadRoadWord,
          typename ReadMaxTunnelHeight,
          typename ReadMinTunnelHeight>
inline GameplayGameOutcome run_gameplay_game(
    const GameplayGameRequest& request,
    const GameplayConfig& config,
    Host& host,
    ReadRoadWord read_road_word,
    ReadMaxTunnelHeight read_max_tunnel_height,
    ReadMinTunnelHeight read_min_tunnel_height) {
    return run_gameplay_game_parent(
        request,
        config,
        host,
        [&](GameplaySession& session) {
            session.show_level_only = request.show_level_only;
            session.show_level_timer = 0;
            session.physics_ticks = 0;
            return run_gameplay_session(
                session,
                config,
                request.control_device,
                host,
                read_road_word,
                read_max_tunnel_height,
                read_min_tunnel_height);
        });
}

static_assert(kGameplayCompletionDelayTicks == 36 * 3 / 4);
static_assert(kGameplayScreenHeight - kGameplayDashboardY == 62);
static_assert(gameplay_gravity_indicator_value(4) == 100);
static_assert(gameplay_gravity_indicator_value(20) == 1700);
static_assert(gameplay_opening_sprite_index(0, 0) == 14);
static_assert(
    gameplay_completion_display(false).x == 104 &&
    gameplay_completion_display(true).x == 132);

} // namespace skyroads
