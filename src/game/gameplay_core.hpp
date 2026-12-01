// SkyRoads faithful fixed-tick gameplay core.
//
// This is the authored semantic parent for the target's 1010:2324..2AF8
// region.  The related historical source supplied the original vocabulary and
// high-level intent; every child with non-trivial 16-bit arithmetic is the
// target-proven implementation already used by the compatibility laboratory.
//
// Product code sees named state, inputs, a road reader, and an ordered sound
// tape.  It does not see registers, segment offsets, instruction addresses,
// guest memory, generated blocks, or PortForge types.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "car_inside_something.hpp"
#include "car_inside_tunnel.hpp"
#include "change_coordinates.hpp"
#include "jump_planning.hpp"
#include "process_slab.hpp"
#include "road_cell.hpp"
#include "sfx_event.hpp"

namespace skyroads {

enum class CrashType : uint16_t {
    None = 0,
    Wall = 1,
    Explosion = 2,
    Hole = 3,
    FuelOut = 4,
    OxygenOut = 5,
    TunnelMissed = 6,
    Abort = 7,
};

struct InputActions {
    // Original semantic range is -1, 0, +1.  Keeping signed words makes the
    // target's multiplication/wrap behavior available to boundary tests too.
    int16_t throttle = 0;
    int16_t steer = 0;
    bool jump = false;
};

struct GameplayConfig {
    uint16_t road_length = 0;   // road rows
    uint16_t gravity = 8;       // source range 4..20
    uint16_t oxygen_time = 42;  // seconds
    uint16_t fuel_distance = 200;
    bool adjust_jumps = false;
};

struct GameplayState {
    Coordinates position{UINT32_C(3) << 16, UINT16_C(0x8000),
                         UINT16_C(0x2800)};

    int32_t forward_velocity = 0; // 16.16 road rows per fixed tick
    int16_t steering_angle = 0;   // cross-road pixels per road row
    int16_t sink_velocity = 0;    // 1/128 pixel per fixed tick
    int16_t vertical_velocity = 0;
    int32_t jump_velocity_adjustment = 0;
    uint16_t current_jump_adjusted = 0;

    uint16_t fuel = 30000;
    uint16_t oxygen = 30000;
    CrashType crash = CrashType::None;
    uint16_t crash_time = 0;
    uint16_t burning_time = 0;
    int16_t vertical_acceleration = 0;

    // Non-volatile 36 Hz time and the timestamp written by gen_sound_fx.
    // They make the bounce debounce deterministic without querying an audio
    // device or allowing presentation to mutate gameplay.
    uint16_t clock = 0;
    uint16_t sound_started_at = 0;
};

// The original game_body is one long-lived function.  These are the stack
// locals whose values cross the 1010:2324 fixed-tick back edge.  Keeping them
// in a named owner is materially different from carrying a guest stack.
struct GameplayPersistent {
    uint16_t jump_adjusted = 0;
    uint16_t jumping = 0;
    uint16_t jump_start_height = 0;
    uint16_t on_ground = 1;
    uint16_t slippery = 0;
    uint16_t sticky = 0;
    uint16_t sink_distance = 0;
    uint16_t previous_target_height = UINT16_C(0x2800);
};

struct GameplaySfxEmission {
    SfxEvent event = SfxEvent::Explosion;
    uint16_t clock = 0;
    Coordinates position{};
    int32_t forward_velocity = 0;
    uint16_t fuel = 0;
    uint16_t oxygen = 0;
    CrashType crash = CrashType::None;
    uint16_t burning_time = 0;
};

inline constexpr std::size_t kGameplaySfxCapacity = 8;

struct GameplaySfxTape {
    std::array<GameplaySfxEmission, kGameplaySfxCapacity> events{};
    std::size_t count = 0;
    bool overflow = false;
};

enum class GameplayTickExit : uint8_t {
    Continue,
    RoadEnd,
};

struct GameplayTickResult {
    GameplayState state{};
    GameplayPersistent persistent{};
    GameplayTickExit exit = GameplayTickExit::Continue;
    GameplaySfxTape sfx{};

    // Useful semantic evidence for adapters/tests; none is required to
    // continue product execution.
    uint16_t road_word = 0;
    bool hole = false;
    Coordinates requested{};
    ChangeCoordinatesResult movement{};
};

inline constexpr uint16_t kGameplayGround = 80 * 128;
inline constexpr uint16_t kGameplayRoof = kGameplayGround + 20 * 128;
inline constexpr uint16_t kGameplayDoubleRoof =
    kGameplayGround + 40 * 128;
inline constexpr uint32_t kGameplayStart = UINT32_C(3) << 16;
inline constexpr uint32_t kRoadEndMargin = UINT32_C(1) << 15;
inline constexpr uint16_t kSlipperySlab = 8;
inline constexpr int32_t kMaximumForwardVelocity = 0x2AAA;
inline constexpr int32_t kStandingForwardVelocity = 0x0618;
inline constexpr int32_t kSpeedAcceleration = 0x004B;
inline constexpr int32_t kWallSlowdown = 0x0097;
inline constexpr int32_t kCrashSpeed = 0x0E38;
inline constexpr int16_t kNormalSteeringAngle = 29;
inline constexpr int16_t kJumpImpulse = 0x0480;
inline constexpr int16_t kTerminalFallVelocity = -106;
inline constexpr int16_t kExplosionAcceleration = 39;
inline constexpr int16_t kMaximumExplosionVelocity = 71;
inline constexpr uint16_t kSteeringHeight = 30 * 128;
inline constexpr uint16_t kMaximumGravity = 20;
inline constexpr uint16_t kMinimumBounceSinkDistance = 2;
inline constexpr uint16_t kBounceThresholdFactor = 260;
inline constexpr int16_t kSinkAcceleration = 17;
inline constexpr uint16_t kPushDistance = 29 * 128 / 4;
inline constexpr unsigned kSinkScanLimit = 29 / 2;
inline constexpr uint16_t kSoundEffectLength = 8;

namespace gameplay_detail {

inline constexpr uint32_t bits_from_i32(int32_t value) {
    if (value >= 0) return static_cast<uint32_t>(value);
    return std::numeric_limits<uint32_t>::max() -
           static_cast<uint32_t>(-(value + 1));
}

inline constexpr int32_t i32_from_bits(uint32_t bits) {
    if (bits <= static_cast<uint32_t>(
                    std::numeric_limits<int32_t>::max())) {
        return static_cast<int32_t>(bits);
    }
    return -1 - static_cast<int32_t>(
                    std::numeric_limits<uint32_t>::max() - bits);
}

inline constexpr int16_t i16_from_bits(uint16_t bits) {
    if (bits <= static_cast<uint16_t>(
                    std::numeric_limits<int16_t>::max())) {
        return static_cast<int16_t>(bits);
    }
    return static_cast<int16_t>(
        -1 - static_cast<int32_t>(
                 std::numeric_limits<uint16_t>::max() - bits));
}

inline constexpr uint16_t bits_from_i16(int16_t value) {
    return static_cast<uint16_t>(
        value >= 0 ? static_cast<uint32_t>(value)
                   : UINT32_C(0x10000) -
                         static_cast<uint32_t>(-(static_cast<int32_t>(value))));
}

inline constexpr int32_t wrap_i32(int64_t value) {
    return i32_from_bits(
        static_cast<uint32_t>(static_cast<uint64_t>(value)));
}

inline constexpr int16_t wrap_i16(int32_t value) {
    return i16_from_bits(
        static_cast<uint16_t>(static_cast<uint32_t>(value)));
}

inline constexpr int32_t add_i32(int32_t lhs, int32_t rhs) {
    return i32_from_bits(bits_from_i32(lhs) + bits_from_i32(rhs));
}

inline constexpr int32_t subtract_i32(int32_t lhs, int32_t rhs) {
    return i32_from_bits(bits_from_i32(lhs) - bits_from_i32(rhs));
}

inline constexpr int32_t clamp_forward_velocity(int32_t value) {
    if (value < 0) return 0;
    if (value > kMaximumForwardVelocity)
        return kMaximumForwardVelocity;
    return value;
}

inline constexpr int16_t signed_divide_i32_to_i16(
    int32_t numerator, int32_t denominator) {
    return wrap_i16(numerator / denominator);
}

inline constexpr int16_t damped_bounce(int16_t velocity) {
    // -(5*vz)/10.  Both the IMUL result and the following NEG are 16-bit
    // operations in the target before IDIV consumes the numerator.  In
    // particular, NEG(0x8000) remains 0x8000 rather than widening to +32768.
    const int16_t product = wrap_i16(
        static_cast<int32_t>(velocity) * 5);
    const int16_t negated = wrap_i16(
        -static_cast<int32_t>(product));
    return wrap_i16(static_cast<int32_t>(negated) / 10);
}

inline constexpr uint16_t wrapped_abs_i16(int16_t value) {
    const uint16_t bits = bits_from_i16(value);
    return value > 0 ? bits : static_cast<uint16_t>(0u - bits);
}

inline constexpr uint16_t roof_for_type(uint16_t index) {
    constexpr std::array<uint16_t, 6> roofs{{
        kGameplayGround,
        kGameplayRoof,
        kGameplayRoof,
        kGameplayRoof,
        kGameplayDoubleRoof,
        kGameplayDoubleRoof,
    }};
    return index < roofs.size() ? roofs[index] : 0;
}

inline constexpr uint16_t decrement_resource(
    uint16_t value, uint16_t decrement) {
    const uint16_t next =
        static_cast<uint16_t>(value - decrement);
    return next > kMaxFuel ? 0 : next;
}

inline void emit(
    GameplayTickResult& result, SfxEvent event) {
    if (result.sfx.count == result.sfx.events.size()) {
        result.sfx.overflow = true;
        result.state.sound_started_at = result.state.clock;
        return;
    }
    result.sfx.events[result.sfx.count++] = {
        event,
        result.state.clock,
        result.state.position,
        result.state.forward_velocity,
        result.state.fuel,
        result.state.oxygen,
        result.state.crash,
        result.state.burning_time,
    };
    result.state.sound_started_at = result.state.clock;
}

inline void emit_process_slab(
    GameplayTickResult& result,
    const ProcessSlabSfxEmission& emission) {
    GameplayState at_call = result.state;
    at_call.forward_velocity =
        emission.state_at_emission.vx;
    at_call.crash =
        static_cast<CrashType>(
            emission.state_at_emission.crash_type);
    at_call.burning_time =
        emission.state_at_emission.burning_time;
    at_call.fuel = emission.state_at_emission.fuel;
    at_call.oxygen = emission.state_at_emission.oxy;

    if (result.sfx.count == result.sfx.events.size()) {
        result.sfx.overflow = true;
        result.state.sound_started_at = result.state.clock;
        return;
    }
    result.sfx.events[result.sfx.count++] = {
        emission.event,
        at_call.clock,
        at_call.position,
        at_call.forward_velocity,
        at_call.fuel,
        at_call.oxygen,
        at_call.crash,
        at_call.burning_time,
    };
    result.state.sound_started_at = result.state.clock;
}

inline constexpr bool timer_sound_playing(
    const GameplayState& state) {
    return state.clock <
           static_cast<uint16_t>(
               state.sound_started_at + kSoundEffectLength);
}

inline constexpr uint32_t road_end_threshold(uint16_t road_length) {
    return (static_cast<uint32_t>(road_length) << 16) -
           kRoadEndMargin;
}

inline constexpr uint16_t movement_cross_delta(
    int32_t forward_velocity, int16_t steering_angle,
    bool sticky) {
    const int32_t moving = add_i32(
        forward_velocity,
        sticky ? 0 : kStandingForwardVelocity);
    const int32_t product = wrap_i32(
        static_cast<int64_t>(moving) * steering_angle);
    return static_cast<uint16_t>(
        static_cast<uint32_t>(product / 0x0200));
}

inline constexpr int16_t initial_vertical_acceleration(
    uint16_t gravity) {
    const uint32_t numerator =
        UINT32_C(45) * UINT32_C(128) * gravity;
    return wrap_i16(
        -static_cast<int32_t>(numerator / (20u * 20u)));
}

} // namespace gameplay_detail

inline GameplayState initial_gameplay_state(
    const GameplayConfig& config) {
    GameplayState state;
    state.vertical_acceleration =
        gameplay_detail::initial_vertical_acceleration(config.gravity);
    return state;
}

inline GameplayPersistent initial_gameplay_persistent() {
    return GameplayPersistent{};
}

// Default faithful Sound Blaster busy rule used by the exact target: a sound
// is busy while the 16-bit non-volatile clock precedes start+8.
struct TimerSoundBusy {
    bool operator()(const GameplayState& state) const {
        return gameplay_detail::timer_sound_playing(state);
    }
};

template <typename ReadRoadWord, typename ReadMaxTunnelHeight,
          typename ReadMinTunnelHeight, typename IsSoundBusy>
inline GameplayTickResult gameplay_tick(
    const GameplayState& input_state,
    const GameplayPersistent& input_persistent,
    const GameplayConfig& config,
    const InputActions& input,
    ReadRoadWord read_road_word,
    ReadMaxTunnelHeight read_max_tunnel_height,
    ReadMinTunnelHeight read_min_tunnel_height,
    IsSoundBusy is_sound_busy) {
    GameplayTickResult result;
    result.state = input_state;
    result.persistent = input_persistent;

    auto road_word_at = [&](const RoadCellResult& cell) {
        return read_road_word(cell);
    };
    auto max_tunnel_height = [&](uint16_t segment) {
        return read_max_tunnel_height(segment);
    };
    auto min_tunnel_height = [&](uint16_t segment) {
        return read_min_tunnel_height(segment);
    };
    auto inside = [&](const Coordinates& position) {
        return car_inside_something(
                   {
                       static_cast<uint16_t>(position.x),
                       static_cast<uint16_t>(position.x >> 16),
                       position.y,
                       position.z,
                   },
                   road_word_at,
                   max_tunnel_height,
                   min_tunnel_height)
            .inside;
    };

    // 2324..23C9: classify the current road cell and apply its effect.
    const RoadCellResult current_cell = road_cell_offset(
        static_cast<uint16_t>(result.state.position.x),
        static_cast<uint16_t>(result.state.position.x >> 16),
        result.state.position.y);
    uint16_t slab = current_cell.in_range
        ? road_word_at(current_cell)
        : 0;
    result.hole = slab == 0;

    if (result.persistent.on_ground != 0) {
        if (result.state.position.z > kGameplayGround) {
            const uint16_t roof =
                gameplay_detail::roof_for_type(
                    static_cast<uint16_t>(slab >> 8));
            slab = result.state.position.z == roof
                ? static_cast<uint16_t>(slab >> 4)
                : 0;
        }

        ProcessSlabState slab_state{
            result.state.forward_velocity,
            static_cast<uint16_t>(result.state.crash),
            result.state.burning_time,
            result.state.fuel,
            result.state.oxygen,
        };
        const ProcessSlabResult processed =
            process_slab(slab_state, slab);
        result.state.forward_velocity = processed.state.vx;
        result.state.crash =
            static_cast<CrashType>(processed.state.crash_type);
        result.state.burning_time = processed.state.burning_time;
        result.state.fuel = processed.state.fuel;
        result.state.oxygen = processed.state.oxy;
        for (std::size_t i = 0; i < processed.sfx_event_count; ++i) {
            gameplay_detail::emit_process_slab(
                result, processed.sfx_events[i]);
        }

        result.persistent.slippery =
            (slab & kSlabMask) == kSlipperySlab ? 1 : 0;
        result.persistent.sticky =
            (slab & kSlabMask) == kBrakeSlab ? 1 : 0;
    } else {
        result.persistent.sticky = 0;
    }
    result.road_word = slab;

    // 23CA..2420: completion is an early exit to display_road_end.  The
    // lifecycle adapter/product shell owns that display and its return value.
    if (result.state.position.x >=
        gameplay_detail::road_end_threshold(config.road_length)) {
        const CarInsideTunnelResult tunnel = car_inside_tunnel(
            {
                static_cast<uint16_t>(result.state.position.x),
                static_cast<uint16_t>(result.state.position.x >> 16),
                result.state.position.y,
                result.state.position.z,
            },
            road_word_at,
            [&](uint16_t segment) {
                return CarInsideTunnelClipBounds{
                    max_tunnel_height(segment),
                    min_tunnel_height(segment),
                };
            });
        if (tunnel.inside_tunnel &&
            result.state.crash == CrashType::None) {
            result.exit = GameplayTickExit::RoadEnd;
            return result;
        }
    }

    // 2421..24B9: collision bounce/debounce.  previous_target_height and
    // sink_distance are deliberately carried; the machine's first semantic
    // use is guarded by the same short-circuit conditions as the source.
    if (result.state.position.z !=
        result.persistent.previous_target_height) {
        const uint16_t threshold = static_cast<uint16_t>(
            (static_cast<uint16_t>(
                 kBounceThresholdFactor * config.gravity)) /
            8u);
        const bool may_bounce =
            (result.state.sink_velocity == 0 ||
             result.persistent.sink_distance >=
                 kMinimumBounceSinkDistance) &&
            gameplay_detail::wrapped_abs_i16(
                result.state.vertical_velocity) >= threshold &&
            result.state.burning_time == 0;
        if (may_bounce) {
            if (result.state.crash == CrashType::None &&
                result.state.vertical_velocity < 0 &&
                !is_sound_busy(result.state)) {
                gameplay_detail::emit(result, SfxEvent::Bounce);
            }
            result.state.vertical_velocity =
                gameplay_detail::damped_bounce(
                    result.state.vertical_velocity);
        } else {
            result.state.vertical_velocity = 0;
        }
    }

    // 24BA..25AB: controls, speed, steering and jump latch are disabled after
    // a crash, but gravity and collision settling below remain active.
    if (result.state.crash == CrashType::None) {
        const int32_t speed_delta = gameplay_detail::wrap_i32(
            static_cast<int64_t>(input.throttle) *
            kSpeedAcceleration);
        result.state.forward_velocity =
            gameplay_detail::clamp_forward_velocity(
                gameplay_detail::add_i32(
                    result.state.forward_velocity, speed_delta));

        if (result.persistent.slippery == 0) {
            const uint16_t height_since_jump = static_cast<uint16_t>(
                result.state.position.z -
                result.persistent.jump_start_height);
            if ((result.persistent.jumping == 0 && !result.hole) ||
                (result.state.steering_angle == 0 &&
                 result.state.vertical_velocity > 0 &&
                 height_since_jump < kSteeringHeight)) {
                result.state.steering_angle =
                    gameplay_detail::wrap_i16(
                        static_cast<int32_t>(input.steer) *
                        kNormalSteeringAngle);
            }
        }

        if (result.persistent.jumping == 0 &&
            !result.hole && input.jump &&
            config.gravity < kMaximumGravity) {
            result.state.vertical_velocity = kJumpImpulse;
            result.persistent.jumping = 1;
            result.persistent.jump_start_height =
                result.state.position.z;
        }
    }

    // 25AC..25DA: target-proven projected jump adjustment.
    if (config.adjust_jumps &&
        result.persistent.jumping != 0 &&
        result.persistent.jump_adjusted == 0 &&
        result.state.position.z >=
            kGameplayGround + kSteeringHeight) {
        AdjustJumpState adjustment_input;
        adjustment_input.jump = {
            result.state.position.x,
            result.state.position.y,
            result.state.position.z,
            result.state.forward_velocity,
            result.state.steering_angle,
            result.state.vertical_velocity,
        };
        adjustment_input.vx_adjust =
            result.state.jump_velocity_adjustment;
        adjustment_input.current_jump_adjusted =
            result.state.current_jump_adjusted;
        const AdjustJumpResult adjustment = adjust_jump(
            adjustment_input,
            {
                result.state.vertical_acceleration,
                result.state.sink_velocity,
                input.throttle,
            },
            road_word_at);
        result.state.forward_velocity =
            adjustment.state.jump.vx;
        result.state.steering_angle =
            adjustment.state.jump.ay;
        result.state.jump_velocity_adjustment =
            adjustment.state.vx_adjust;
        result.state.current_jump_adjusted =
            adjustment.state.current_jump_adjusted;
        result.persistent.jump_adjusted = 1;
    }

    // 25DB..2634: normal gravity/fall clamp, or explosion lift.
    if (result.state.burning_time == 0) {
        if (result.state.position.z >= kGameplayGround) {
            result.state.vertical_velocity =
                gameplay_detail::wrap_i16(
                    static_cast<int32_t>(
                        result.state.vertical_velocity) +
                    result.state.vertical_acceleration);
        } else if (result.state.vertical_velocity >
                   kTerminalFallVelocity) {
            result.state.vertical_velocity =
                kTerminalFallVelocity;
        }
    } else {
        if (result.state.vertical_velocity < 0) {
            result.state.vertical_velocity = 0;
        }
        if (result.state.vertical_velocity <
            kMaximumExplosionVelocity) {
            result.state.vertical_velocity =
                gameplay_detail::wrap_i16(
                    static_cast<int32_t>(
                        result.state.vertical_velocity) +
                    kExplosionAcceleration);
        } else {
            result.state.vertical_velocity =
                kMaximumExplosionVelocity;
        }
    }

    // 2635..26EB: compute the requested endpoint and run the target-proven
    // swept coordinate resolver.
    result.requested.x =
        result.state.position.x +
        gameplay_detail::bits_from_i32(
            result.state.forward_velocity);
    const uint16_t cross_delta =
        gameplay_detail::movement_cross_delta(
            result.state.forward_velocity,
            result.state.steering_angle,
            result.persistent.sticky != 0);
    result.requested.y = static_cast<uint16_t>(
        result.state.position.y + cross_delta +
        static_cast<uint16_t>(
            static_cast<int32_t>(
                result.state.sink_velocity)));
    result.requested.z = static_cast<uint16_t>(
        result.state.position.z +
        static_cast<uint16_t>(
            static_cast<int32_t>(
                result.state.vertical_velocity)));

    if ((result.state.position.y < kJumpLeftBorder &&
         result.requested.y > kJumpRightBorder) ||
        (result.requested.y < kJumpLeftBorder &&
         result.state.position.y > kJumpRightBorder)) {
        result.requested.y = result.state.position.y;
    }

    result.movement = change_coordinates(
        {result.state.position, result.requested}, inside);
    result.state.position = result.movement.position;

    // 26EC..27A2: if forward progress was blocked at the requested cross
    // coordinate, try the two original side pushes.
    if (result.state.position.x != result.requested.x &&
        result.state.position.y == result.requested.y &&
        inside({
            result.requested.x,
            result.state.position.y,
            result.state.position.z,
        })) {
        Coordinates probe{
            result.requested.x,
            static_cast<uint16_t>(
                result.state.position.y - kPushDistance),
            result.state.position.z,
        };
        if (!inside(probe)) {
            result.state.position.y =
                static_cast<uint16_t>(
                    result.state.position.y - kPushDistance);
            result.requested.x = result.state.position.x;
            gameplay_detail::emit(result, SfxEvent::Push);
        } else {
            probe.y = static_cast<uint16_t>(
                result.state.position.y + kPushDistance);
            if (!inside(probe)) {
                result.state.position.y =
                    static_cast<uint16_t>(
                        result.state.position.y + kPushDistance);
                result.requested.x = result.state.position.x;
                gameplay_detail::emit(result, SfxEvent::Push);
            }
        }
    }

    // 27A3..283B: unresolved forward collision.
    if (result.state.position.x != result.requested.x) {
        if (result.state.forward_velocity >= kCrashSpeed &&
            result.state.burning_time == 0) {
            result.state.burning_time = 1;
            gameplay_detail::emit(result, SfxEvent::Explosion);
            if (result.state.crash == CrashType::None) {
                result.state.crash = CrashType::Wall;
            }
        } else if (result.state.position.x >
                   result.requested.x -
                       gameplay_detail::bits_from_i32(
                           result.state.forward_velocity)) {
            gameplay_detail::emit(result, SfxEvent::Push);
        }
        result.state.forward_velocity = 0;
    }

    // 283C..28D6: cross-road contact clears steering/sink motion and brakes.
    if (result.state.position.y != result.requested.y) {
        result.state.steering_angle = 0;
        if ((result.state.sink_velocity > 0 &&
             result.requested.y > result.state.position.y) ||
            (result.state.sink_velocity < 0 &&
             result.requested.y < result.state.position.y)) {
            result.state.sink_velocity = 0;
        }
        result.state.forward_velocity =
            gameplay_detail::clamp_forward_velocity(
                gameplay_detail::add_i32(
                    result.state.forward_velocity,
                    -kWallSlowdown));
    }

    // 28D7..2A23: landing and the lateral sink/centering scan.
    result.persistent.on_ground = 0;
    if (result.state.position.z != result.requested.z &&
        result.state.vertical_velocity < 0) {
        result.persistent.jumping = 0;
        result.persistent.jump_adjusted = 0;
        result.state.current_jump_adjusted = 0;
        result.persistent.on_ground = 1;
        result.state.forward_velocity =
            gameplay_detail::clamp_forward_velocity(
                gameplay_detail::subtract_i32(
                    result.state.forward_velocity,
                    result.state.jump_velocity_adjustment));
        result.state.jump_velocity_adjustment = 0;

        int16_t sink_direction = 0;
        const uint16_t probe_height =
            static_cast<uint16_t>(
                result.state.position.z - 1u);
        for (unsigned i = 1; i <= kSinkScanLimit; ++i) {
            if (!inside({
                    result.state.position.x,
                    static_cast<uint16_t>(
                        result.state.position.y + i * kCrossUnit),
                    probe_height,
                })) {
                ++sink_direction;
                result.persistent.sink_distance =
                    static_cast<uint16_t>(i);
                break;
            }
        }
        for (unsigned i = 1; i <= kSinkScanLimit; ++i) {
            if (!inside({
                    result.state.position.x,
                    static_cast<uint16_t>(
                        result.state.position.y - i * kCrossUnit),
                    probe_height,
                })) {
                --sink_direction;
                result.persistent.sink_distance =
                    static_cast<uint16_t>(i);
                break;
            }
        }
        if (sink_direction != 0) {
            result.state.sink_velocity =
                gameplay_detail::wrap_i16(
                    static_cast<int32_t>(
                        result.state.sink_velocity) +
                    sink_direction * kSinkAcceleration);
        } else {
            result.state.sink_velocity = 0;
        }
    }

    // 2A24..2A34: unsigned wrapped-below-floor clamp.
    if (result.state.position.z > 0x7FFFu) {
        result.state.position.z = 0;
    }

    // 2A35..2AE9: fuel/oxygen consumption and crash timers.
    if (result.state.crash == CrashType::None) {
        const uint16_t oxygen_divisor = static_cast<uint16_t>(
            static_cast<uint32_t>(config.oxygen_time) * 36u);
        if (oxygen_divisor != 0) {
            result.state.oxygen = gameplay_detail::decrement_resource(
                result.state.oxygen,
                static_cast<uint16_t>(
                    kMaxOxy / oxygen_divisor));
        }

        if (config.fuel_distance != 0) {
            const uint32_t rate =
                kMaxFuel / config.fuel_distance;
            const int32_t product = gameplay_detail::wrap_i32(
                static_cast<int64_t>(rate) *
                result.state.forward_velocity);
            const uint16_t decrement =
                static_cast<uint16_t>(
                    static_cast<uint32_t>(
                        product / INT32_C(0x10000)));
            result.state.fuel = gameplay_detail::decrement_resource(
                result.state.fuel, decrement);
        }
    }

    if (result.state.crash == CrashType::None) {
        if (result.state.position.z < kGameplayGround) {
            result.state.crash = CrashType::Hole;
        }
        if (result.state.fuel == 0) {
            result.state.crash = CrashType::FuelOut;
        }
        if (result.state.oxygen == 0) {
            result.state.crash = CrashType::OxygenOut;
        }
    } else {
        result.state.crash_time =
            static_cast<uint16_t>(
                result.state.crash_time + 1u);
    }

    // 2AEA..2AF8: burning time is advanced after every other transition.
    if (result.state.burning_time != 0) {
        result.state.burning_time =
            static_cast<uint16_t>(
                result.state.burning_time + 1u);
    }
    result.persistent.previous_target_height =
        result.requested.z;
    return result;
}

template <typename ReadRoadWord, typename ReadMaxTunnelHeight,
          typename ReadMinTunnelHeight>
inline GameplayTickResult gameplay_tick(
    const GameplayState& input_state,
    const GameplayPersistent& input_persistent,
    const GameplayConfig& config,
    const InputActions& input,
    ReadRoadWord read_road_word,
    ReadMaxTunnelHeight read_max_tunnel_height,
    ReadMinTunnelHeight read_min_tunnel_height) {
    return gameplay_tick(
        input_state, input_persistent, config, input,
        read_road_word, read_max_tunnel_height,
        read_min_tunnel_height, TimerSoundBusy{});
}

static_assert(
    gameplay_detail::initial_vertical_acceleration(8) == -115);
static_assert(kMaximumForwardVelocity == 0x2AAA);
static_assert(kStandingForwardVelocity == 0x0618);
static_assert(kPushDistance == 0x03A0);
static_assert(
    gameplay_detail::road_end_threshold(3) == UINT32_C(0x00028000));

} // namespace skyroads
