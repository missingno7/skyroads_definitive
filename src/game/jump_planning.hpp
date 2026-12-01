// SkyRoads jump-planning gameplay semantics.
//
// Target routines:
//   1010:1C62  slab_bad
//   1010:1CCD  simulate_jump
//   1010:1DFA  adjust_jump
//
// This header is deliberately independent of PortForge and guest memory.  The
// related original source supplied the names and the high-level composition;
// the arithmetic below follows the target's decoded 16-bit instruction order.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "road_cell.hpp"

namespace skyroads {

inline constexpr uint16_t kSlabBadTypeMask = 0x0F00;
inline constexpr uint16_t kSlabBadTunnelType = 0x0100;
inline constexpr uint16_t kSlabBadValueMask = 0x000F;
inline constexpr uint16_t kSlabBadFireValue = 0x000C;

inline constexpr uint16_t kJumpGround = 0x2800;
inline constexpr uint16_t kJumpLeftBorder = 0x2F80;
inline constexpr uint16_t kJumpRightBorder = 0xD080;
inline constexpr int32_t kJumpStandingVx = 0x0618;
inline constexpr int32_t kJumpMaximumVx = 0x2AAA;
inline constexpr int32_t kJumpSpeedAcceleration = 0x004B;
inline constexpr int16_t kMaximumJumpAdjustment = 6;
inline constexpr std::size_t kMaximumJumpSimulations =
    1 + 4 * static_cast<std::size_t>(kMaximumJumpAdjustment);

enum class SlabBadReason : uint8_t {
    EmptyRoad,
    Fire,
    Tunnel,
    SafeSlab,
};

struct SlabBadResult {
    bool bad = false;
    SlabBadReason reason = SlabBadReason::SafeSlab;
    RoadCellResult road{};
    uint16_t road_word = 0;
    uint16_t slab_type = 0;
    uint16_t slab_value = 0;
};

namespace jump_detail {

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

inline constexpr int32_t wrap_i32(int64_t value) {
    return i32_from_bits(static_cast<uint32_t>(
        static_cast<uint64_t>(value)));
}

inline constexpr int32_t add_i32(int32_t lhs, int32_t rhs) {
    return i32_from_bits(bits_from_i32(lhs) + bits_from_i32(rhs));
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

inline constexpr int16_t wrap_i16(int32_t value) {
    return i16_from_bits(static_cast<uint16_t>(
        static_cast<uint32_t>(value)));
}

inline constexpr int32_t multiply_i32_i16_wrapped(
    int32_t lhs, int16_t rhs) {
    return wrap_i32(
        static_cast<int64_t>(lhs) * static_cast<int64_t>(rhs));
}

inline constexpr int32_t signed_divide_512(int32_t value) {
    return value / 0x0200;
}

// adjust_jump uses two different compiler arithmetic routes.  The lateral
// trial executes 16-bit IMUL, discards DX with CWD, then IDIVs the wrapped AX.
// The speed trial uses the compiler's 32-bit multiply/divide helpers, so its
// product wraps to a dword before division.
inline constexpr int32_t lateral_fraction_tenths(
    int16_t value, int16_t tenths) {
    const int16_t wrapped_product = wrap_i16(
        static_cast<int32_t>(value) * static_cast<int32_t>(tenths));
    return static_cast<int32_t>(wrapped_product) / 10;
}

inline constexpr int32_t speed_fraction_tenths(
    int32_t value, int16_t tenths) {
    const int32_t wrapped_product = wrap_i32(
        static_cast<int64_t>(value) * static_cast<int64_t>(tenths));
    return wrapped_product / 10;
}

} // namespace jump_detail

template <typename ReadRoadWord>
inline SlabBadResult slab_bad(
    uint32_t x, uint16_t y, ReadRoadWord& read_road_word) {
    SlabBadResult result;
    result.road = road_cell_offset(
        static_cast<uint16_t>(x),
        static_cast<uint16_t>(x >> 16), y);
    if (result.road.in_range) {
        result.road_word = read_road_word(result.road);
    }

    result.slab_type =
        static_cast<uint16_t>(result.road_word & kSlabBadTypeMask);
    uint16_t slab = result.road_word;
    if (result.slab_type != 0) {
        if (result.slab_type == kSlabBadTunnelType) {
            result.reason = SlabBadReason::Tunnel;
            return result;
        }
        slab = static_cast<uint16_t>(slab >> 4);
    }
    result.slab_value =
        static_cast<uint16_t>(slab & kSlabBadValueMask);

    if (result.slab_value == kSlabBadFireValue) {
        result.bad = true;
        result.reason = SlabBadReason::Fire;
    } else if (result.slab_value == 0 && result.slab_type == 0) {
        result.bad = true;
        result.reason = SlabBadReason::EmptyRoad;
    } else {
        result.reason = SlabBadReason::SafeSlab;
    }
    return result;
}

template <typename ReadRoadWord>
inline SlabBadResult slab_bad(
    uint32_t x, uint16_t y, ReadRoadWord&& read_road_word) {
    auto reader = read_road_word;
    return slab_bad(x, y, reader);
}

struct JumpKinematics {
    uint32_t x = 0;
    uint16_t y = 0;
    uint16_t z = 0;
    int32_t vx = 0;
    int16_t ay = 0;
    int16_t vz = 0;
};

inline constexpr bool operator==(
    const JumpKinematics& lhs, const JumpKinematics& rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z &&
           lhs.vx == rhs.vx && lhs.ay == rhs.ay && lhs.vz == rhs.vz;
}

struct JumpEnvironment {
    int16_t z_acc = 0;
    int16_t sink_vy = 0;
    int16_t vertical_control = 0;
};

enum class SimulateJumpExit : uint8_t {
    SafeLanding,
    LeftBoundary,
    RightBoundary,
    PreviousSlabBad,
    LandingSlabBad,
};

struct SimulateJumpResult {
    bool successful = false;
    SimulateJumpExit exit = SimulateJumpExit::SafeLanding;
    JumpKinematics state{};
    uint32_t previous_x = 0;
    uint16_t previous_y = 0;
    uint16_t steps = 0;
    bool previous_slab_checked = false;
    bool landing_slab_checked = false;
    SlabBadResult previous_slab{};
    SlabBadResult landing_slab{};
};

template <typename ReadRoadWord>
inline SimulateJumpResult simulate_jump(
    const JumpKinematics& input, const JumpEnvironment& environment,
    ReadRoadWord read_road_word) {
    SimulateJumpResult result;
    result.state = input;

    do {
        ++result.steps;
        result.previous_x = result.state.x;
        result.previous_y = result.state.y;

        result.state.vz = jump_detail::wrap_i16(
            static_cast<int32_t>(result.state.vz) + environment.z_acc);
        result.state.x += jump_detail::bits_from_i32(result.state.vx);

        const int32_t moving_vx = jump_detail::add_i32(
            result.state.vx, kJumpStandingVx);
        const int32_t lateral_product =
            jump_detail::multiply_i32_i16_wrapped(
                moving_vx, result.state.ay);
        const int32_t lateral_delta =
            jump_detail::signed_divide_512(lateral_product);
        result.state.y = static_cast<uint16_t>(
            static_cast<uint32_t>(result.state.y) +
            static_cast<uint32_t>(lateral_delta) +
            static_cast<uint32_t>(
                static_cast<int32_t>(environment.sink_vy)));

        if (result.state.y < kJumpLeftBorder) {
            result.exit = SimulateJumpExit::LeftBoundary;
            return result;
        }
        if (result.state.y > kJumpRightBorder) {
            result.exit = SimulateJumpExit::RightBoundary;
            return result;
        }

        result.state.z = static_cast<uint16_t>(
            static_cast<uint32_t>(result.state.z) +
            static_cast<uint32_t>(
                static_cast<int32_t>(result.state.vz)));

        const int32_t speed_delta = jump_detail::wrap_i32(
            static_cast<int64_t>(environment.vertical_control) *
            kJumpSpeedAcceleration);
        result.state.vx =
            jump_detail::add_i32(result.state.vx, speed_delta);
        if (result.state.vx < 0) {
            result.state.vx = 0;
        } else if (result.state.vx > kJumpMaximumVx) {
            result.state.vx = kJumpMaximumVx;
        }
    } while (result.state.z > kJumpGround);

    result.previous_slab_checked = true;
    result.previous_slab = slab_bad(
        result.previous_x, result.previous_y, read_road_word);
    if (result.previous_slab.bad) {
        result.exit = SimulateJumpExit::PreviousSlabBad;
        return result;
    }

    result.landing_slab_checked = true;
    result.landing_slab = slab_bad(
        result.state.x, result.state.y, read_road_word);
    if (result.landing_slab.bad) {
        result.exit = SimulateJumpExit::LandingSlabBad;
        return result;
    }

    result.successful = true;
    result.exit = SimulateJumpExit::SafeLanding;
    return result;
}

enum class JumpAdjustment : uint8_t {
    None,
    Original,
    LateralIncrease,
    LateralDecrease,
    SpeedIncrease,
    SpeedDecrease,
};

struct AdjustJumpState {
    JumpKinematics jump{};
    int32_t vx_adjust = 0;
    uint16_t current_jump_adjusted = 0;
};

struct AdjustJumpResult {
    AdjustJumpState state{};
    bool found_safe_jump = false;
    JumpAdjustment adjustment = JumpAdjustment::None;
    int16_t adjustment_tenths = 0;
    std::array<JumpKinematics, kMaximumJumpSimulations> simulations{};
    std::size_t simulation_count = 0;
};

template <typename ReadRoadWord>
inline AdjustJumpResult adjust_jump(
    const AdjustJumpState& input, const JumpEnvironment& environment,
    ReadRoadWord read_road_word) {
    AdjustJumpResult result;
    result.state = input;

    auto try_current = [&]() {
        result.simulations[result.simulation_count++] = result.state.jump;
        return simulate_jump(
                   result.state.jump, environment, read_road_word)
            .successful;
    };

    if (try_current()) {
        result.found_safe_jump = true;
        result.adjustment = JumpAdjustment::Original;
        return result;
    }

    const int32_t original_vx = result.state.jump.vx;
    const int16_t original_ay = result.state.jump.ay;
    int16_t adjustment = 1;
    for (; adjustment <= kMaximumJumpAdjustment; ++adjustment) {
        const int32_t lateral_fraction =
            jump_detail::lateral_fraction_tenths(
                original_ay, adjustment);
        result.state.jump.ay = jump_detail::wrap_i16(
            static_cast<int32_t>(original_ay) + lateral_fraction);
        if (try_current()) {
            result.found_safe_jump = true;
            result.adjustment = JumpAdjustment::LateralIncrease;
            break;
        }

        result.state.jump.ay = jump_detail::wrap_i16(
            static_cast<int32_t>(original_ay) - lateral_fraction);
        if (try_current()) {
            result.found_safe_jump = true;
            result.adjustment = JumpAdjustment::LateralDecrease;
            break;
        }
        result.state.jump.ay = original_ay;

        const int32_t speed_fraction =
            jump_detail::speed_fraction_tenths(
                original_vx, adjustment);
        result.state.jump.vx =
            jump_detail::add_i32(original_vx, speed_fraction);
        if (result.state.jump.vx < kJumpMaximumVx && try_current()) {
            result.found_safe_jump = true;
            result.adjustment = JumpAdjustment::SpeedIncrease;
            break;
        }

        result.state.jump.vx =
            jump_detail::add_i32(
                original_vx,
                jump_detail::wrap_i32(
                    -static_cast<int64_t>(speed_fraction)));
        if (try_current()) {
            result.found_safe_jump = true;
            result.adjustment = JumpAdjustment::SpeedDecrease;
            break;
        }
        result.state.jump.vx = original_vx;
    }

    result.adjustment_tenths = adjustment;
    result.state.vx_adjust = jump_detail::add_i32(
        result.state.jump.vx,
        jump_detail::wrap_i32(-static_cast<int64_t>(original_vx)));
    if (adjustment <= kMaximumJumpAdjustment) {
        result.state.current_jump_adjusted = 1;
    }
    return result;
}

static_assert(jump_detail::bits_from_i32(-1) == UINT32_C(0xFFFFFFFF));
static_assert(jump_detail::i32_from_bits(UINT32_C(0x80000000)) ==
              std::numeric_limits<int32_t>::min());
static_assert(jump_detail::add_i32(
                  std::numeric_limits<int32_t>::max(), 1) ==
              std::numeric_limits<int32_t>::min());
static_assert(jump_detail::wrap_i16(0x8000) ==
              std::numeric_limits<int16_t>::min());
static_assert(jump_detail::lateral_fraction_tenths(30000, 2) == -553);
static_assert(jump_detail::speed_fraction_tenths(
                  std::numeric_limits<int32_t>::max(), 2) == 0);

} // namespace skyroads
