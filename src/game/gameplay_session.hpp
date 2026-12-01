// SkyRoads faithful gameplay-session lifecycle.
//
// This is the clean semantic parent of gameplay_tick.  It mirrors the
// target's 1010:1FD9..2B0E blocking session body without exposing registers,
// guest memory, machine offsets, PortForge types, or presentation internals.
// A host supplies the volatile timer, key state, controls, display/page
// commands, and ordered audio output.  GameplaySession is the sole owner of
// gameplay and long-lived tick state for the duration of the call.
#pragma once

#include <cstdint>
#include <type_traits>
#include <utility>

#include "gameplay_core.hpp"

namespace skyroads {

enum class GameplayControlDevice : uint16_t {
    Keyboard = 0,
    Joystick = 1,
    Mouse = 2,
    Demo = 3,
};

// Three stack words are deliberately read before a guaranteed write in the
// original target.  An exact compatibility boundary must capture them rather
// than silently inventing values.  Product callers may use these deterministic
// semantic defaults.
struct GameplaySessionEntryWords {
    uint16_t jump_start_height = 0;
    uint16_t sink_distance = 0;
    uint16_t previous_target_height = kGameplayGround;
};

struct GameplaySession {
    GameplayState gameplay{};
    GameplayPersistent persistent{};

    // Target locals BP-2 and BP-4.
    uint16_t computed_time = 0;
    uint16_t frame_time = 0;

    // Target global last_demo_controls.  It is reset by game_body before any
    // input sampling; the input seam may use it when adapting recorded demos.
    uint16_t last_demo_controls = 0;

    // display_controls owns this warning-blink edge latch.  The game()
    // wrapper initializes it to zero immediately before entering game_body.
    uint16_t previous_warning_blink = 0;

    // DEMO_VERSION show_level_only preview (sky2.c: show_level_only=Cur>=3
    // in the German shareware demo). game.c zeroes the player controls and,
    // after SHOW_LEVEL_TIME ticks, forces an explosion.
    bool show_level_only = false;
    uint16_t show_level_timer = 0;

    // Statistics only (not authoritative state, not hashed): fixed physics
    // steps executed this road, used for best-time tracking. The 16-bit
    // game clock cannot serve: road_end resets it and it wraps.
    uint32_t physics_ticks = 0;
};

inline constexpr uint16_t kShowLevelTime = 4u * 36u;  // game.c SHOW_LEVEL_TIME

enum class GameplaySessionExit : uint8_t {
    Aborted,
    TerminalCrash,
    RoadCompleted,
};

struct GameplaySessionResult {
    GameplaySessionExit exit = GameplaySessionExit::Aborted;
    CrashType crash = CrashType::Abort;

    constexpr uint16_t target_return_value() const {
        if (exit == GameplaySessionExit::RoadCompleted) {
            return static_cast<uint16_t>(CrashType::None);
        }
        if (exit == GameplaySessionExit::Aborted) {
            return static_cast<uint16_t>(CrashType::Abort);
        }
        return static_cast<uint16_t>(crash);
    }
};

inline constexpr uint16_t kGameplayRoadEndTime = 2 * 36;
inline constexpr uint16_t kGameplayBurningTerminalTime = 14 * 3;
inline constexpr uint16_t kGameplayCrashTerminalTime = 3 * 36;
inline constexpr uint16_t kGameplayMouseCenterX = 160;
inline constexpr uint16_t kGameplayMouseCenterY = 100;
inline constexpr uint16_t kGameplayWarningBlinkPeriod = 9;

inline GameplaySession initialize_gameplay_session(
    const GameplayConfig& config,
    const GameplaySessionEntryWords& entry_words = {}) {
    GameplaySession session;
    session.gameplay = initial_gameplay_state(config);
    session.gameplay.position = {
        kGameplayStart, UINT16_C(0x8000), kGameplayGround};
    session.gameplay.forward_velocity = 0;
    session.gameplay.steering_angle = 0;
    session.gameplay.sink_velocity = 0;
    session.gameplay.vertical_velocity = 0;
    session.gameplay.jump_velocity_adjustment = 0;
    session.gameplay.current_jump_adjusted = 0;
    session.gameplay.fuel = kMaxFuel;
    session.gameplay.oxygen = kMaxOxy;
    session.gameplay.crash = CrashType::None;
    session.gameplay.crash_time = 0;
    session.gameplay.burning_time = 0;
    session.gameplay.clock = 0;
    session.gameplay.sound_started_at = 0;

    session.persistent.jump_adjusted = 0;
    session.persistent.jumping = 0;
    session.persistent.jump_start_height =
        entry_words.jump_start_height;
    session.persistent.on_ground = 1;
    session.persistent.slippery = 0;
    session.persistent.sticky = 0;
    session.persistent.sink_distance =
        entry_words.sink_distance;
    session.persistent.previous_target_height =
        entry_words.previous_target_height;

    session.computed_time = 0;
    session.frame_time = 0;
    session.last_demo_controls = 0;
    session.previous_warning_blink = 0;
    return session;
}

inline constexpr bool gameplay_session_terminal(
    const GameplayState& state) {
    const bool explosion_finished =
        state.burning_time == 0 ||
        state.burning_time > kGameplayBurningTerminalTime;
    const bool terminal_reason =
        state.crash == CrashType::Wall ||
        state.crash == CrashType::Explosion ||
        (state.crash == CrashType::Hole &&
         state.burning_time != 0) ||
        state.crash_time >= kGameplayCrashTerminalTime;
    return explosion_finished && terminal_reason;
}

inline constexpr GameplaySessionResult gameplay_abort_result() {
    return {
        GameplaySessionExit::Aborted,
        CrashType::Abort,
    };
}

inline constexpr GameplaySessionResult gameplay_crash_result(
    CrashType crash) {
    return {
        GameplaySessionExit::TerminalCrash,
        crash,
    };
}

inline constexpr GameplaySessionResult gameplay_complete_result() {
    return {
        GameplaySessionExit::RoadCompleted,
        CrashType::None,
    };
}

namespace gameplay_session_detail {

template <typename Host>
inline void synchronize_clock(
    GameplaySession& session, Host& host) {
    session.gameplay.clock = host.clock();
}

template <typename Host>
inline void write_clock(
    GameplaySession& session, Host& host, uint16_t value) {
    session.gameplay.clock = value;
    host.set_clock(value);
}

template <typename Host>
inline void wait_while_clock_equals(
    GameplaySession& session, Host& host, uint16_t captured) {
    do {
        synchronize_clock(session, host);
    } while (session.gameplay.clock == captured);
}

template <typename Host>
inline void deliver_sfx(
    Host& host, const GameplaySfxTape& tape) {
    for (std::size_t i = 0; i != tape.count; ++i) {
        host.emit_sfx(tape.events[i]);
    }
}

// Hosts may accept the live state at the control read (needed for the
// position-indexed demo); older hosts provide read_controls() only.
template <typename H, typename = void>
struct host_reads_live_state : std::false_type {};
template <typename H>
struct host_reads_live_state<
    H, std::void_t<decltype(std::declval<H&>().read_controls(
           std::declval<const GameplayState&>()))>> : std::true_type {};

template <typename Host>
inline InputActions read_host_controls(Host& host, const GameplaySession& session) {
    if constexpr (host_reads_live_state<Host>::value) {
        return host.read_controls(session.gameplay);
    } else {
        return host.read_controls();
    }
}

// Hosts may observe every physics step (controls, the clock the step saw,
// and its result); hosts without observe_tick are unaffected.
template <typename H, typename = void>
struct host_observes_ticks : std::false_type {};
template <typename H>
struct host_observes_ticks<
    H, std::void_t<decltype(std::declval<H&>().observe_tick(
           std::declval<const InputActions&>(), std::declval<uint16_t>(),
           std::declval<const GameplayTickResult&>()))>> : std::true_type {};

template <typename Host>
inline void observe_host_tick(Host& host, const InputActions& controls, uint16_t clock,
                              const GameplayTickResult& tick) {
    if constexpr (host_observes_ticks<Host>::value) {
        host.observe_tick(controls, clock, tick);
    } else {
        (void)host;
        (void)controls;
        (void)clock;
        (void)tick;
    }
}

// game.c 1365-1371, evaluated once per fixed tick before the physics step.
template <typename Host>
inline void apply_show_level_only(GameplaySession& session, Host& host) {
    if (!session.show_level_only) return;
    if (session.show_level_timer++ >= kShowLevelTime &&
        session.gameplay.crash == CrashType::None &&
        session.gameplay.burning_time == 0) {
        session.gameplay.crash = CrashType::Explosion;
        session.gameplay.burning_time = 1;
        GameplaySfxEmission emission;
        emission.event = SfxEvent::Explosion;
        emission.clock = session.gameplay.clock;
        emission.position = session.gameplay.position;
        emission.forward_velocity = session.gameplay.forward_velocity;
        emission.fuel = session.gameplay.fuel;
        emission.oxygen = session.gameplay.oxygen;
        emission.crash = session.gameplay.crash;
        emission.burning_time = session.gameplay.burning_time;
        host.emit_sfx(emission);
    }
}

} // namespace gameplay_session_detail

inline constexpr bool gameplay_warning_blink_on(uint16_t clock) {
    return clock % kGameplayWarningBlinkPeriod >
           kGameplayWarningBlinkPeriod / 2u;
}

// Semantic part of display_controls.  HUD pixels stay in the host, but the
// rising-edge warning SFX and its debounce timestamp are gameplay-owned.
template <typename Host>
inline void update_gameplay_warning(
    GameplaySession& session, Host& host) {
    const uint16_t blink =
        gameplay_warning_blink_on(session.gameplay.clock) ? 1 : 0;
    const bool resource_out =
        session.gameplay.crash == CrashType::OxygenOut ||
        session.gameplay.crash == CrashType::FuelOut;
    if (resource_out &&
        blink != session.previous_warning_blink &&
        blink != 0) {
        const GameplaySfxEmission warning{
            SfxEvent::FuelOut,
            session.gameplay.clock,
            session.gameplay.position,
            session.gameplay.forward_velocity,
            session.gameplay.fuel,
            session.gameplay.oxygen,
            session.gameplay.crash,
            session.gameplay.burning_time,
        };
        session.gameplay.sound_started_at =
            session.gameplay.clock;
        host.emit_sfx(warning);
    }
    session.previous_warning_blink = blink;
}

template <typename Host>
inline GameplaySessionResult run_gameplay_road_end(
    GameplaySession& session, Host& host);

template <typename Host, typename ReadRoadWord,
          typename ReadMaxTunnelHeight,
          typename ReadMinTunnelHeight>
inline GameplaySessionResult run_gameplay_session(
    GameplaySession& session,
    const GameplayConfig& config,
    GameplayControlDevice control_device,
    Host& host,
    ReadRoadWord read_road_word,
    ReadMaxTunnelHeight read_max_tunnel_height,
    ReadMinTunnelHeight read_min_tunnel_height);

// Resume the target immediately after display_controls returned to
// game_body (1010:22F8). The frame, HUD, warning edge, frame_time, and current
// clock have already been produced. The host must advance the captured outer
// display interval before entering this function, exactly as its ordinary
// display_controls seam does.
template <typename Host, typename ReadRoadWord,
          typename ReadMaxTunnelHeight,
          typename ReadMinTunnelHeight>
inline GameplaySessionResult
run_gameplay_session_after_display_controls(
    GameplaySession& session,
    const GameplayConfig& config,
    GameplayControlDevice control_device,
    Host& host,
    ReadRoadWord read_road_word,
    ReadMaxTunnelHeight read_max_tunnel_height,
    ReadMinTunnelHeight read_min_tunnel_height) {
    gameplay_session_detail::wait_while_clock_equals(
        session, host, session.frame_time);
    host.switch_pages();

    InputActions controls{};
    if (control_device != GameplayControlDevice::Demo) {
        controls = gameplay_session_detail::read_host_controls(host, session);
        if (session.show_level_only) controls = InputActions{};
    }
    for (;;) {
        gameplay_session_detail::synchronize_clock(session, host);
        if (!(session.computed_time < session.gameplay.clock)) {
            break;
        }
        if (control_device == GameplayControlDevice::Demo) {
            controls = gameplay_session_detail::read_host_controls(host, session);
        }
        gameplay_session_detail::apply_show_level_only(session, host);
        const uint16_t tick_clock = session.gameplay.clock;
        const GameplayTickResult tick = gameplay_tick(
            session.gameplay,
            session.persistent,
            config,
            controls,
            read_road_word,
            read_max_tunnel_height,
            read_min_tunnel_height,
            [&](const GameplayState& state) {
                return host.sound_busy(state);
            });
        session.gameplay = tick.state;
        ++session.physics_ticks;
        session.persistent = tick.persistent;
        gameplay_session_detail::deliver_sfx(host, tick.sfx);
        gameplay_session_detail::observe_host_tick(host, controls, tick_clock, tick);
        if (tick.exit == GameplayTickExit::RoadEnd) {
            return run_gameplay_road_end(session, host);
        }
        session.computed_time = static_cast<uint16_t>(
            session.computed_time + 1u);
    }
    return run_gameplay_session(
        session,
        config,
        control_device,
        host,
        read_road_word,
        read_max_tunnel_height,
        read_min_tunnel_height);
}

// Exact target road-end transition (1010:0F05):
//   z=0; Time=0; while Time<72 { Escape; display(0); wait one timer
//   change; switch pages; x+=vx; }.
//
// Host contract used here:
//   uint16_t clock();
//   void set_clock(uint16_t);
//   bool escape_key();
//   void display_frame(const GameplayState&, bool sticky);
//   void switch_pages();
template <typename Host>
inline GameplaySessionResult run_gameplay_road_end(
    GameplaySession& session, Host& host) {
    session.gameplay.position.z = 0;
    gameplay_session_detail::write_clock(session, host, 0);

    for (;;) {
        gameplay_session_detail::synchronize_clock(session, host);
        if (session.gameplay.clock >= kGameplayRoadEndTime) {
            return gameplay_complete_result();
        }
        if (host.escape_key()) {
            return gameplay_abort_result();
        }

        host.display_frame(session.gameplay, false);
        const uint16_t displayed_at = host.clock();
        gameplay_session_detail::wait_while_clock_equals(
            session, host, displayed_at);
        host.switch_pages();
        session.gameplay.position.x +=
            gameplay_detail::bits_from_i32(
                session.gameplay.forward_velocity);
    }
}

// Blocking semantic equivalent of target game_body.
//
// In addition to the road-end methods above, Host supplies:
//   void center_mouse(uint16_t x, uint16_t y);
//   bool pause_key();
//   bool any_key();
//   void display_controls(const GameplayState&);
//   InputActions read_controls();
//   bool sound_busy(const GameplayState&);
//   void emit_sfx(const GameplaySfxEmission&);
//
// ReadRoadWord/ReadMaxTunnelHeight/ReadMinTunnelHeight are the same immutable
// level seams accepted by gameplay_tick.
template <typename Host, typename ReadRoadWord,
          typename ReadMaxTunnelHeight,
          typename ReadMinTunnelHeight>
inline GameplaySessionResult run_gameplay_session(
    GameplaySession& session,
    const GameplayConfig& config,
    GameplayControlDevice control_device,
    Host& host,
    ReadRoadWord read_road_word,
    ReadMaxTunnelHeight read_max_tunnel_height,
    ReadMinTunnelHeight read_min_tunnel_height) {
    if (control_device == GameplayControlDevice::Mouse) {
        host.center_mouse(
            kGameplayMouseCenterX, kGameplayMouseCenterY);
    }

    InputActions controls{};
    for (;;) {
        gameplay_session_detail::synchronize_clock(session, host);
        if (session.gameplay.clock < session.computed_time) {
            session.computed_time = 0;
            gameplay_session_detail::write_clock(session, host, 0);
        }
        session.frame_time = session.gameplay.clock;

        if (host.pause_key()) {
            while (host.pause_key()) {
            }
            while (!host.any_key()) {
            }
            if (host.escape_key()) {
                return gameplay_abort_result();
            }
            while (host.any_key()) {
            }
            gameplay_session_detail::write_clock(
                session, host, session.frame_time);
        }
        if (host.escape_key()) {
            return gameplay_abort_result();
        }

        if (gameplay_session_terminal(session.gameplay)) {
            return gameplay_crash_result(
                session.gameplay.crash);
        }

        host.display_frame(
            session.gameplay,
            session.persistent.sticky != 0);
        host.display_controls(session.gameplay);
        gameplay_session_detail::synchronize_clock(session, host);
        update_gameplay_warning(session, host);
        gameplay_session_detail::wait_while_clock_equals(
            session, host, session.frame_time);
        host.switch_pages();

        if (control_device != GameplayControlDevice::Demo) {
            controls = gameplay_session_detail::read_host_controls(host, session);
            if (session.show_level_only) controls = InputActions{};
        }

        for (;;) {
            gameplay_session_detail::synchronize_clock(
                session, host);
            if (!(session.computed_time <
                  session.gameplay.clock)) {
                break;
            }

            if (control_device == GameplayControlDevice::Demo) {
                controls = gameplay_session_detail::read_host_controls(host, session);
            }
            gameplay_session_detail::apply_show_level_only(session, host);

            const uint16_t tick_clock = session.gameplay.clock;
            const GameplayTickResult tick = gameplay_tick(
                session.gameplay,
                session.persistent,
                config,
                controls,
                read_road_word,
                read_max_tunnel_height,
                read_min_tunnel_height,
                [&](const GameplayState& state) {
                    return host.sound_busy(state);
                });
            session.gameplay = tick.state;
            ++session.physics_ticks;
            session.persistent = tick.persistent;
            gameplay_session_detail::deliver_sfx(host, tick.sfx);
            gameplay_session_detail::observe_host_tick(host, controls, tick_clock, tick);

            if (tick.exit == GameplayTickExit::RoadEnd) {
                return run_gameplay_road_end(session, host);
            }
            session.computed_time =
                static_cast<uint16_t>(
                    session.computed_time + 1u);
        }
    }
}

static_assert(kGameplayBurningTerminalTime == 42);
static_assert(kGameplayCrashTerminalTime == 108);
static_assert(kGameplayRoadEndTime == 72);
static_assert(
    gameplay_complete_result().target_return_value() == 0);
static_assert(gameplay_abort_result().target_return_value() == 7);

} // namespace skyroads
