// SkyRoads — gameplay collision predicate: is the car inside a tunnel?
//
// Original: 1010:0533.  The routine composes the road-cell lookup at 1010:04C0
// with two pieces of gameplay logic:
//
//   * only road-word kinds 0x0100, 0x0300, and 0x0500 participate;
//   * the car's lateral coordinate selects a mirrored clip-table segment, and
//     its vertical coordinate is compared with that segment's clip midpoint.
//
// This header is the PortForge-free semantic implementation.  It receives
// typed readers instead of guest memory, and its overload without an explicit
// RoadCellResult calls road_cell_offset directly.  skyroads_hooks.hpp is only
// the compatibility adapter: it maps DGROUP, reconstructs the guest register
// and flag residue, reproduces dead-stack writes, and charges original time.
#pragma once

#include <cstdint>

#include "road_cell.hpp"

namespace skyroads {

inline constexpr uint16_t kCarInsideTunnelRoadKindMask = 0x0F00;
inline constexpr uint16_t kCarInsideTunnelRoadKindLow = 0x0100;
inline constexpr uint16_t kCarInsideTunnelRoadKindMiddle = 0x0300;
inline constexpr uint16_t kCarInsideTunnelRoadKindHigh = 0x0500;

inline constexpr uint16_t kCarInsideTunnelCrossUnit = 0x0080;
inline constexpr uint16_t kCarInsideTunnelCrossBias =
    0xFFCF; // -49, with uint16 wrap
inline constexpr uint16_t kCarInsideTunnelSegmentWidth = 0x002E;
inline constexpr uint16_t kCarInsideTunnelSegmentCenter = 0x0017;
inline constexpr uint16_t kCarInsideTunnelSegmentLimit = 0x0025;
inline constexpr uint16_t kCarInsideTunnelHeightBias =
    0xDE00; // -0x2200, with uint16 wrap

struct CarInsideTunnelInput {
    uint16_t track_lo = 0;
    uint16_t track_hi = 0;
    uint16_t cross = 0;
    uint16_t height = 0;
};

struct CarInsideTunnelClipBounds {
    uint16_t low = 0;
    uint16_t high = 0;
};

enum class CarInsideTunnelArm : uint8_t {
    UnsupportedRoadKind,
    SegmentCulled,
    ComparedClipMidpoint,
};

enum class CarInsideTunnelMirror : uint8_t {
    None,
    Negative,
    Zero,
};

struct CarInsideTunnelSegment {
    CarInsideTunnelMirror mirror = CarInsideTunnelMirror::None;
    uint16_t raw = 0;
    uint16_t value = 0;
    uint16_t remainder = 0;
};

// This is the 056C..05A1 arithmetic, including the two distinct routes to the
// `1 - segment` mirror operation.  Keeping `raw` and `mirror` is semantic path
// information: the compatibility adapter uses it to reproduce the original's
// path-specific flags and instruction cost without re-deciding the predicate.
inline constexpr CarInsideTunnelSegment car_inside_tunnel_segment(
    uint16_t cross) {
    const uint16_t biased = static_cast<uint16_t>(
        static_cast<uint16_t>(cross / kCarInsideTunnelCrossUnit) +
        kCarInsideTunnelCrossBias);
    const uint16_t remainder =
        static_cast<uint16_t>(biased % kCarInsideTunnelSegmentWidth);
    const uint16_t raw =
        static_cast<uint16_t>(kCarInsideTunnelSegmentCenter - remainder);

    CarInsideTunnelSegment result;
    result.raw = raw;
    result.value = raw;
    result.remainder = remainder;
    if (raw > 0x7FFF) {
        result.mirror = CarInsideTunnelMirror::Negative;
        result.value = static_cast<uint16_t>(1u - raw);
    } else if (raw == 0) {
        result.mirror = CarInsideTunnelMirror::Zero;
        result.value = 1;
    }
    return result;
}

inline constexpr bool car_inside_tunnel_supported_road_kind(
    uint16_t road_kind) {
    return road_kind == kCarInsideTunnelRoadKindLow ||
           road_kind == kCarInsideTunnelRoadKindMiddle ||
           road_kind == kCarInsideTunnelRoadKindHigh;
}

struct CarInsideTunnelResult {
    bool inside_tunnel = false;
    CarInsideTunnelArm arm = CarInsideTunnelArm::UnsupportedRoadKind;
    RoadCellResult road{};
    uint16_t road_word = 0;
    uint16_t road_kind = 0;
    CarInsideTunnelSegment segment{};
    uint16_t vertical_row = 0;
    CarInsideTunnelClipBounds clip{};
    uint16_t clip_midpoint = 0;
    uint16_t clip_parity = 0;
};

// The readers are deliberately lazy.  An out-of-range road lookup reads no
// road word, and an unsupported road kind reads no clip bounds, exactly like
// the original control flow.
template <typename ReadRoadWord, typename ReadClipBounds>
inline CarInsideTunnelResult car_inside_tunnel(
    const CarInsideTunnelInput& input, const RoadCellResult& road,
    ReadRoadWord&& read_road_word, ReadClipBounds&& read_clip_bounds) {
    CarInsideTunnelResult result;
    result.road = road;
    if (road.in_range) result.road_word = read_road_word(road);
    result.road_kind =
        static_cast<uint16_t>(
            result.road_word & kCarInsideTunnelRoadKindMask);
    if (!car_inside_tunnel_supported_road_kind(result.road_kind))
        return result;

    result.segment = car_inside_tunnel_segment(input.cross);
    if (result.segment.value > kCarInsideTunnelSegmentLimit) {
        result.arm = CarInsideTunnelArm::SegmentCulled;
        return result;
    }

    result.arm = CarInsideTunnelArm::ComparedClipMidpoint;
    const uint16_t adjusted_height =
        static_cast<uint16_t>(input.height + kCarInsideTunnelHeightBias);
    result.vertical_row =
        static_cast<uint16_t>(
            adjusted_height / kCarInsideTunnelCrossUnit);
    result.clip = read_clip_bounds(result.segment.value);
    const uint16_t clip_total =
        static_cast<uint16_t>(result.clip.high + result.clip.low);
    result.clip_midpoint = static_cast<uint16_t>(clip_total / 2u);
    result.clip_parity = static_cast<uint16_t>(clip_total % 2u);
    result.inside_tunnel = result.vertical_row < result.clip_midpoint;
    return result;
}

// Product-side composition: native callers use the same road-cell child as the
// compatibility hook, without hook dispatch or a guest call frame.
template <typename ReadRoadWord, typename ReadClipBounds>
inline CarInsideTunnelResult car_inside_tunnel(
    const CarInsideTunnelInput& input, ReadRoadWord&& read_road_word,
    ReadClipBounds&& read_clip_bounds) {
    const RoadCellResult road =
        road_cell_offset(input.track_lo, input.track_hi, input.cross);
    return car_inside_tunnel(
        input, road, read_road_word, read_clip_bounds);
}

// Focused compile-time checks for the recovered unsigned mirror arithmetic.
static_assert(car_inside_tunnel_supported_road_kind(0x0100));
static_assert(car_inside_tunnel_supported_road_kind(0x0300));
static_assert(car_inside_tunnel_supported_road_kind(0x0500));
static_assert(!car_inside_tunnel_supported_road_kind(0x0200));
static_assert(car_inside_tunnel_segment(0x8000).remainder == 23);
static_assert(car_inside_tunnel_segment(0x8000).raw == 0);
static_assert(
    car_inside_tunnel_segment(0x8000).mirror ==
    CarInsideTunnelMirror::Zero);
static_assert(car_inside_tunnel_segment(0x8000).value == 1);
static_assert(
    car_inside_tunnel_segment(0x2480).mirror ==
    CarInsideTunnelMirror::Negative);
static_assert(car_inside_tunnel_segment(0x2480).value == 2);

} // namespace skyroads
