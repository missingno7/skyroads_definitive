// SkyRoads — car collision predicate.
//
// Original: car_inside_something at 1010:1732.  It tests whether the car
// overlaps a road slab or building.  The routine draws no pixels and performs
// no I/O: it reads up to four slabs through get_slab (1010:04C0), then calls
// car_inside_building (1010:1631) for at most two building candidates.
//
// This header is the PortForge-free semantic closure.  Calls to both children
// are ordinary typed C++ calls; guest-memory mapping belongs in a compatibility
// or native-state adapter.
#pragma once

#include <cstdint>

#include "road_cell.hpp"
#include "car_inside_building.hpp"

namespace skyroads {

inline constexpr uint16_t kCarInsideSomethingSlabMask = 0x000F;
inline constexpr uint16_t kCarInsideSomethingBuildingMask = 0x0F00;
inline constexpr uint16_t kCarInsideSomethingRightEdgeYDelta = 0x0700;
inline constexpr uint16_t kCarInsideSomethingLeftEdgeYDelta = 0xF900;
inline constexpr uint16_t kCarInsideSomethingSlabZLimit = 0x2800;
inline constexpr uint16_t kCarInsideSomethingSlabTopDelta = 0x0600;
inline constexpr uint16_t kCarInsideSomethingSlabBottom = 0x2480;
inline constexpr uint16_t kCarInsideSomethingCarHeight = 0x0680;
inline constexpr uint16_t kCarInsideSomethingGround = 0x2800;
inline constexpr uint16_t kCarInsideSomethingYUnit = 0x0080;
inline constexpr uint16_t kCarInsideSomethingDeviationBias = 0xFFCF;
inline constexpr uint16_t kCarInsideSomethingSlabSpan = 0x002E;
inline constexpr uint16_t kCarInsideSomethingCenterDeviation = 0x0017;
inline constexpr uint16_t kCarInsideSomethingAdjacentDeviationBase = 0x002F;
inline constexpr uint16_t kCarInsideSomethingNegativeYDelta = 0xE900;
inline constexpr uint16_t kCarInsideSomethingPositiveYDelta = 0x1700;

struct CarInsideSomethingInput {
    uint16_t x_lo = 0;
    uint16_t x_hi = 0;
    uint16_t y = 0;
    uint16_t z = 0;
};

struct CarInsideSomethingCell {
    RoadCellResult road{};
    uint16_t word = 0;
};

enum class CarInsideSomethingSlabSource : uint8_t {
    None,
    Right,
    Left,
};

enum class CarInsideSomethingDeviationMirror : uint8_t {
    None,
    Negative,
    Zero,
};

struct CarInsideSomethingDeviation {
    CarInsideSomethingDeviationMirror mirror = CarInsideSomethingDeviationMirror::None;
    uint16_t remainder = 0;
    uint16_t raw = 0;
    uint16_t value = 0;
    uint16_t adjacent = 0;
    uint16_t y_delta = kCarInsideSomethingNegativeYDelta;
};

enum class CarInsideSomethingExit : uint8_t {
    InsideSlab,
    BelowBuildingBand,
    NoBuildingType,
    InsideCenterBuilding,
    InsideAdjacentBuilding,
    Clear,
};

struct CarInsideSomethingResult {
    bool inside = false;
    CarInsideSomethingExit exit = CarInsideSomethingExit::Clear;
    CarInsideSomethingSlabSource slab_source =
        CarInsideSomethingSlabSource::None;
    CarInsideSomethingSlabSource building_source =
        CarInsideSomethingSlabSource::None;

    CarInsideSomethingCell right_slab{};
    CarInsideSomethingCell left_slab{};
    CarInsideSomethingCell center_slab{};
    CarInsideSomethingCell adjacent_slab{};
    unsigned slab_probe_count = 0;

    CarInsideSomethingDeviation deviation{};
    bool center_building_tested = false;
    bool adjacent_building_tested = false;
    CarInsideBuildingInput center_building_input{};
    CarInsideBuildingInput adjacent_building_input{};
    CarInsideBuildingResult center_building{};
    CarInsideBuildingResult adjacent_building{};
    unsigned building_probe_count = 0;

    uint16_t slab_top = 0;
    uint16_t car_top = 0;
    uint16_t compare_lhs = 0;
    uint16_t compare_rhs = 0;
};

inline constexpr CarInsideSomethingDeviation car_inside_something_deviation(
    uint16_t y) {
    const uint16_t biased = static_cast<uint16_t>(
        static_cast<uint16_t>(y / kCarInsideSomethingYUnit) +
        kCarInsideSomethingDeviationBias);
    const uint16_t remainder =
        static_cast<uint16_t>(biased % kCarInsideSomethingSlabSpan);
    const uint16_t raw =
        static_cast<uint16_t>(kCarInsideSomethingCenterDeviation - remainder);

    CarInsideSomethingDeviation result;
    result.remainder = remainder;
    result.raw = raw;
    result.value = raw;
    if (raw > 0x7FFF) {
        result.mirror = CarInsideSomethingDeviationMirror::Negative;
        result.value = static_cast<uint16_t>(1u - raw);
        result.y_delta = kCarInsideSomethingPositiveYDelta;
    } else if (raw == 0) {
        result.mirror = CarInsideSomethingDeviationMirror::Zero;
        result.value = 1;
        result.y_delta = kCarInsideSomethingPositiveYDelta;
    }
    result.adjacent = static_cast<uint16_t>(
        kCarInsideSomethingAdjacentDeviationBase - result.value);
    return result;
}

namespace car_inside_something_detail {

template <typename ReadRoadWord>
inline CarInsideSomethingCell read_cell(
    const CarInsideSomethingInput& input, uint16_t y,
    ReadRoadWord& read_road_word) {
    CarInsideSomethingCell cell;
    cell.road =
        road_cell_offset(input.x_lo, input.x_hi, y);
    if (cell.road.in_range) cell.word = read_road_word(cell.road);
    return cell;
}

} // namespace car_inside_something_detail

template <typename ReadRoadWord, typename ReadMaxTunnelZ,
          typename ReadMinTunnelZ>
inline CarInsideSomethingResult car_inside_something(
    const CarInsideSomethingInput& input,
    ReadRoadWord&& read_road_word,
    ReadMaxTunnelZ&& read_max_tunnel_z,
    ReadMinTunnelZ&& read_min_tunnel_z) {
    CarInsideSomethingResult result;

    result.right_slab = car_inside_something_detail::read_cell(
        input,
        static_cast<uint16_t>(input.y + kCarInsideSomethingRightEdgeYDelta),
        read_road_word);
    result.left_slab = car_inside_something_detail::read_cell(
        input,
        static_cast<uint16_t>(input.y + kCarInsideSomethingLeftEdgeYDelta),
        read_road_word);
    result.slab_probe_count = 2;

    if ((result.right_slab.word & kCarInsideSomethingSlabMask) != 0) {
        result.slab_source = CarInsideSomethingSlabSource::Right;
    } else if ((result.left_slab.word & kCarInsideSomethingSlabMask) != 0) {
        result.slab_source = CarInsideSomethingSlabSource::Left;
    }

    if (result.slab_source != CarInsideSomethingSlabSource::None &&
        input.z < kCarInsideSomethingSlabZLimit) {
        result.slab_top = static_cast<uint16_t>(
            input.z + kCarInsideSomethingSlabTopDelta);
        if (result.slab_top > kCarInsideSomethingSlabBottom) {
            result.inside = true;
            result.exit = CarInsideSomethingExit::InsideSlab;
            result.compare_lhs = result.slab_top;
            result.compare_rhs = kCarInsideSomethingSlabBottom;
            return result;
        }
    }

    result.car_top =
        static_cast<uint16_t>(input.z + kCarInsideSomethingCarHeight);
    if (result.car_top <= kCarInsideSomethingGround) {
        result.exit = CarInsideSomethingExit::BelowBuildingBand;
        result.compare_lhs = result.car_top;
        result.compare_rhs = kCarInsideSomethingGround;
        return result;
    }

    const uint16_t left_building =
        static_cast<uint16_t>(
            result.left_slab.word & kCarInsideSomethingBuildingMask);
    if (left_building != 0) {
        result.building_source = CarInsideSomethingSlabSource::Left;
    } else {
        const uint16_t right_building =
            static_cast<uint16_t>(
                result.right_slab.word & kCarInsideSomethingBuildingMask);
        if (right_building == 0) {
            result.exit = CarInsideSomethingExit::NoBuildingType;
            result.compare_lhs = right_building;
            result.compare_rhs = 0;
            return result;
        }
        result.building_source = CarInsideSomethingSlabSource::Right;
    }

    result.center_slab = car_inside_something_detail::read_cell(
        input, input.y, read_road_word);
    ++result.slab_probe_count;
    result.deviation = car_inside_something_deviation(input.y);

    result.center_building_tested = true;
    result.center_building_input = {
        result.center_slab.word, result.deviation.value, input.z};
    result.center_building = car_inside_building(
        result.center_building_input,
        read_max_tunnel_z, read_min_tunnel_z);
    ++result.building_probe_count;
    if (result.center_building.value != 0) {
        result.inside = true;
        result.exit = CarInsideSomethingExit::InsideCenterBuilding;
        result.compare_lhs = result.center_building.value;
        result.compare_rhs = 0;
        return result;
    }

    result.adjacent_slab = car_inside_something_detail::read_cell(
        input,
        static_cast<uint16_t>(
            input.y + result.deviation.y_delta),
        read_road_word);
    ++result.slab_probe_count;
    result.adjacent_building_tested = true;
    result.adjacent_building_input = {
        result.adjacent_slab.word, result.deviation.adjacent, input.z};
    result.adjacent_building = car_inside_building(
        result.adjacent_building_input,
        read_max_tunnel_z, read_min_tunnel_z);
    ++result.building_probe_count;
    result.inside = result.adjacent_building.value != 0;
    result.exit = result.inside
        ? CarInsideSomethingExit::InsideAdjacentBuilding
        : CarInsideSomethingExit::Clear;
    result.compare_lhs = result.adjacent_building.value;
    result.compare_rhs = 0;
    return result;
}

static_assert(car_inside_something_deviation(0x8000).remainder == 23);
static_assert(car_inside_something_deviation(0x8000).raw == 0);
static_assert(
    car_inside_something_deviation(0x8000).mirror ==
    CarInsideSomethingDeviationMirror::Zero);
static_assert(car_inside_something_deviation(0x8000).value == 1);
static_assert(
    car_inside_something_deviation(0x2480).mirror ==
    CarInsideSomethingDeviationMirror::Negative);
static_assert(car_inside_something_deviation(0x2480).value == 2);

} // namespace skyroads
