// SkyRoads — authoritative coordinate update with collision resolution.
//
// Original: 1010:186B.  The routine advances the authoritative x,
// y, and z coordinates toward one requested endpoint.  It first
// samples five evenly-spaced positions to find a blocked interval, commits the
// last safe sample, then refines x, y, and z independently to the
// contact boundary.
//
// This is a PortForge-free semantic core.  Coordinates retain the original
// unsigned 16/32-bit wrap, while IDIV operations use signed truncation toward
// zero.  The generic predicate seam is useful for deterministic tests and
// state ownership; change_coordinates_with_road binds it directly to the
// typed 1010:1732 semantic child.
#pragma once

#include <cstdint>

#include "car_inside_something.hpp"

namespace skyroads {

inline constexpr uint16_t kChangeCoordinatesSweepDivisor = 5;
inline constexpr uint16_t kChangeCoordinatesSweepSteps = 5;
inline constexpr uint32_t kChangeCoordinatesXRefineStart = 0x1000;
inline constexpr uint32_t kChangeCoordinatesXRefineDivisor = 16;
inline constexpr int32_t kChangeCoordinatesAxisRefineStart = 0x007D;
inline constexpr int32_t kChangeCoordinatesAxisRefineDivisor = 5;

struct Coordinates {
    uint32_t x = 0;
    uint16_t y = 0;
    uint16_t z = 0;
};

inline constexpr bool operator==(
    const Coordinates& lhs, const Coordinates& rhs) {
    return lhs.x == rhs.x &&
           lhs.y == rhs.y &&
           lhs.z == rhs.z;
}

inline constexpr bool operator!=(
    const Coordinates& lhs, const Coordinates& rhs) {
    return !(lhs == rhs);
}

struct ChangeCoordinatesInput {
    Coordinates current{};
    Coordinates target{};
};

enum class ChangeCoordinatesExit : uint8_t {
    AlreadyAtTarget,
    Resolved,
};

struct ChangeCoordinatesResult {
    Coordinates position{};
    ChangeCoordinatesExit exit = ChangeCoordinatesExit::Resolved;

    // The sweep tests indices 1..5.  A value of 6 means all five probes were
    // safe; committed_sweep_index is always first_blocked_sweep_index - 1.
    uint16_t first_blocked_sweep_index =
        static_cast<uint16_t>(kChangeCoordinatesSweepSteps + 1);
    uint16_t committed_sweep_index = kChangeCoordinatesSweepSteps;
    bool sweep_blocked = false;

    unsigned sweep_probe_count = 0;
    unsigned x_probe_count = 0;
    unsigned y_probe_count = 0;
    unsigned z_probe_count = 0;
    unsigned total_probe_count = 0;
};

// Interpret a two's-complement word/dword without implementation-defined
// unsigned-to-signed casts.
inline constexpr int32_t change_coordinates_signed16(uint16_t bits) {
    return bits < 0x8000u
        ? static_cast<int32_t>(bits)
        : static_cast<int32_t>(bits) - 0x10000;
}

inline constexpr int64_t change_coordinates_signed32(uint32_t bits) {
    return bits < 0x80000000u
        ? static_cast<int64_t>(bits)
        : static_cast<int64_t>(bits) - INT64_C(0x100000000);
}

inline constexpr uint32_t change_coordinates_mul32(
    uint32_t lhs, uint32_t rhs) {
    return static_cast<uint32_t>(
        static_cast<uint64_t>(lhs) * static_cast<uint64_t>(rhs));
}

inline constexpr uint32_t change_coordinates_signed_div32(
    uint32_t dividend_bits, uint32_t divisor) {
    return static_cast<uint32_t>(
        change_coordinates_signed32(dividend_bits) /
        static_cast<int64_t>(divisor));
}

// 188D..18D5 and its later repeats use:
//   (target-current) * sweep_index; CWD; IDIV 5
// IMUL computes DX:AX, but CWD immediately replaces DX.  Consequently only the
// wrapped low word of the product reaches IDIV.
inline constexpr uint16_t change_coordinates_interpolate16(
    uint16_t target, uint16_t current, uint16_t sweep_index) {
    const uint16_t delta =
        static_cast<uint16_t>(target - current);
    const uint16_t product = static_cast<uint16_t>(
        static_cast<uint32_t>(delta) * sweep_index);
    return static_cast<uint16_t>(
        change_coordinates_signed16(product) /
        static_cast<int32_t>(kChangeCoordinatesSweepDivisor));
}

inline constexpr uint32_t change_coordinates_interpolate_x(
    uint32_t target, uint32_t current, uint16_t sweep_index) {
    const uint32_t delta = target - current;
    return change_coordinates_signed_div32(
        change_coordinates_mul32(delta, sweep_index),
        kChangeCoordinatesSweepDivisor);
}

// 1A37..1A6D (and the z twin) forms an absolute value in a WORD, then
// compares that word with the positive step using signed JGE.  Therefore the
// singular -32768 bit pattern remains 0x8000 and compares as negative: the
// original performs no refinement for that exact delta.
inline constexpr uint16_t change_coordinates_wrapped_abs16(uint16_t bits) {
    return change_coordinates_signed16(bits) > 0
        ? bits
        : static_cast<uint16_t>(0u - bits);
}

inline constexpr bool change_coordinates_axis_delta_at_least(
    uint16_t target, uint16_t current, uint16_t magnitude) {
    return change_coordinates_signed16(
               change_coordinates_wrapped_abs16(
                   static_cast<uint16_t>(target - current))) >=
           change_coordinates_signed16(magnitude);
}

namespace change_coordinates_detail {

inline constexpr Coordinates interpolated_position(
    const Coordinates& start,
    const Coordinates& target,
    uint16_t sweep_index) {
    return {
        start.x + change_coordinates_interpolate_x(
            target.x, start.x, sweep_index),
        static_cast<uint16_t>(
            start.y + change_coordinates_interpolate16(
                target.y, start.y, sweep_index)),
        static_cast<uint16_t>(
            start.z + change_coordinates_interpolate16(
                target.z, start.z, sweep_index)),
    };
}

template <typename IsInsideSomething>
inline bool probe(IsInsideSomething& is_inside_something,
                  const Coordinates& position,
                  unsigned& phase_count,
                  ChangeCoordinatesResult& result) {
    ++phase_count;
    ++result.total_probe_count;
    return is_inside_something(position) != 0;
}

template <typename IsInsideSomething>
inline uint16_t refine_axis(
    uint16_t current, uint16_t target,
    IsInsideSomething& is_inside_something,
    Coordinates& position,
    bool refine_y,
    unsigned& phase_count,
    ChangeCoordinatesResult& result) {
    int32_t step = target > current
        ? kChangeCoordinatesAxisRefineStart
        : -kChangeCoordinatesAxisRefineStart;

    while (step != 0) {
        const uint32_t magnitude =
            static_cast<uint32_t>(step < 0 ? -step : step);
        while (change_coordinates_axis_delta_at_least(
                   target, current,
                   static_cast<uint16_t>(magnitude))) {
            const uint16_t candidate = static_cast<uint16_t>(
                static_cast<uint32_t>(current) +
                static_cast<uint32_t>(step));
            Coordinates candidate_position = position;
            if (refine_y) {
                candidate_position.y = candidate;
            } else {
                candidate_position.z = candidate;
            }
            if (probe(
                    is_inside_something, candidate_position, phase_count, result)) {
                break;
            }
            current = candidate;
            position = candidate_position;
        }
        // C++ signed division, like x86 IDIV, truncates toward zero.
        step /= kChangeCoordinatesAxisRefineDivisor;
    }
    return current;
}

} // namespace change_coordinates_detail

template <typename IsInsideSomething>
inline ChangeCoordinatesResult change_coordinates(
    const ChangeCoordinatesInput& input, IsInsideSomething&& is_inside_something) {
    ChangeCoordinatesResult result;
    result.position = input.current;
    if (input.current == input.target) {
        result.exit = ChangeCoordinatesExit::AlreadyAtTarget;
        result.first_blocked_sweep_index = 0;
        result.committed_sweep_index = 0;
        return result;
    }

    // 18A4..191C: search five interpolation samples for the first collision.
    uint16_t sweep_index = 1;
    for (; sweep_index <= kChangeCoordinatesSweepSteps; ++sweep_index) {
        const Coordinates candidate =
            change_coordinates_detail::interpolated_position(
                input.current, input.target, sweep_index);
        if (change_coordinates_detail::probe(
                is_inside_something, candidate, result.sweep_probe_count, result)) {
            result.sweep_blocked = true;
            break;
        }
    }
    result.first_blocked_sweep_index = sweep_index;
    result.committed_sweep_index =
        static_cast<uint16_t>(sweep_index - 1);

    // 191F..197D: commit the last safe interpolation sample.
    result.position = change_coordinates_detail::interpolated_position(
        input.current, input.target, result.committed_sweep_index);

    // 198E..19FD: refine the forward x coordinate.  The original treats
    // target-current as an unsigned dword and only advances in the positive
    // direction, reducing 0x1000 by unsigned division by 16 each pass.
    uint32_t x_step = kChangeCoordinatesXRefineStart;
    while (x_step != 0) {
        while (input.target.x - result.position.x >= x_step) {
            Coordinates candidate = result.position;
            candidate.x += x_step;
            if (change_coordinates_detail::probe(
                    is_inside_something, candidate, result.x_probe_count, result)) {
                break;
            }
            result.position = candidate;
        }
        x_step /= kChangeCoordinatesXRefineDivisor;
    }

    // 1A03..1A98: y refinement; 1A9B..1B30: z refinement.
    result.position.y = change_coordinates_detail::refine_axis(
        result.position.y, input.target.y, is_inside_something,
        result.position, true, result.y_probe_count, result);
    result.position.z = change_coordinates_detail::refine_axis(
        result.position.z, input.target.z, is_inside_something,
        result.position, false, result.z_probe_count, result);
    return result;
}

template <typename ReadRoadWord, typename ReadMaxTunnelZ,
          typename ReadMinTunnelZ>
inline ChangeCoordinatesResult change_coordinates_with_road(
    const ChangeCoordinatesInput& input,
    ReadRoadWord&& read_road_word,
    ReadMaxTunnelZ&& read_max_tunnel_z,
    ReadMinTunnelZ&& read_min_tunnel_z) {
    return change_coordinates(
        input,
        [&](const Coordinates& position) {
            const CarInsideSomethingResult inside_something = car_inside_something(
                {
                    static_cast<uint16_t>(position.x),
                    static_cast<uint16_t>(position.x >> 16),
                    position.y,
                    position.z,
                },
                read_road_word, read_max_tunnel_z, read_min_tunnel_z);
            return inside_something.inside;
        });
}

static_assert(change_coordinates_signed16(0x7FFF) == 32767);
static_assert(change_coordinates_signed16(0x8000) == -32768);
static_assert(change_coordinates_signed32(0xFFFFFFFFu) == -1);
static_assert(change_coordinates_signed_div32(0xFFFFFFFBu, 5) == 0xFFFFFFFFu);
static_assert(change_coordinates_interpolate16(0x8100, 0x8000, 1) == 51);
static_assert(change_coordinates_wrapped_abs16(0x8000) == 0x8000);
static_assert(!change_coordinates_axis_delta_at_least(0x0000, 0x8000, 125));

} // namespace skyroads
