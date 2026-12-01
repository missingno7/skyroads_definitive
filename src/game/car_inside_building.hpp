// SkyRoads — building collision predicate.
//
// Original: car_inside_building at 1010:1631.  This leaf is used exclusively
// by car_inside_something (1010:1732).  It tests one slab type at a lateral
// deviation and z coordinate.  The result is normally 0/1, but the original
// default arm returns the masked slab type itself.
//
// The tunnel-bound readers are lazy and ordered: a tunnel reads min_tunnel_z
// first and max_tunnel_z only when that comparison passes, while arches may
// avoid all table reads.
#pragma once

#include <cstdint>

namespace skyroads {

inline constexpr uint16_t kBuildingTypeMask = 0x0F00;
inline constexpr uint16_t kTunnelSlab = 0x0100;
inline constexpr uint16_t kWallSlab = 0x0200;
inline constexpr uint16_t kArchSlab = 0x0300;
inline constexpr uint16_t kDoubleWallSlab = 0x0400;
inline constexpr uint16_t kDoubleArchSlab = 0x0500;
inline constexpr uint16_t kBuildingDeviationLimit = 0x0025;
inline constexpr uint16_t kBuildingRelativeZBias = 0xDE00;
inline constexpr uint16_t kBuildingZUnit = 0x0080;
inline constexpr uint16_t kRoofHeight = 0x3200;
inline constexpr uint16_t kDoubleRoofHeight = 0x3C00;

struct CarInsideBuildingInput {
    uint16_t slab = 0;
    uint16_t y_deviation = 0;
    uint16_t z = 0;
};

struct CarInsideBuildingBounds {
    uint16_t max_tunnel_z = 0;
    uint16_t min_tunnel_z = 0;
};

enum class CarInsideBuildingArm : uint8_t {
    DeviationOutOfRange,
    Tunnel,
    Wall,
    Arch,
    DoubleWall,
    DoubleArch,
    DefaultType,
};

// The fields after `value` retain semantic path information needed by a
// future exact-state adapter.  They do not expose a machine, guest addresses,
// registers, or instruction pointers to product code.
struct CarInsideBuildingResult {
    uint16_t value = 0;
    CarInsideBuildingArm arm = CarInsideBuildingArm::DefaultType;
    bool second_test = false;
    uint16_t relative_z = 0;
    uint16_t relative_z_remainder = 0;
    bool bx_written = false;
    uint16_t bx = 0;
    uint16_t compare_lhs = 0;
    uint16_t compare_rhs = 0;
};

inline constexpr uint16_t building_relative_z(uint16_t z) {
    return static_cast<uint16_t>(
        static_cast<uint16_t>(z + kBuildingRelativeZBias) /
        kBuildingZUnit);
}

inline constexpr uint16_t building_relative_z_remainder(uint16_t z) {
    return static_cast<uint16_t>(
        static_cast<uint16_t>(z + kBuildingRelativeZBias) %
        kBuildingZUnit);
}

template <typename ReadMaxTunnelZ, typename ReadMinTunnelZ>
inline CarInsideBuildingResult car_inside_building(
    const CarInsideBuildingInput& input,
    ReadMaxTunnelZ&& read_max_tunnel_z,
    ReadMinTunnelZ&& read_min_tunnel_z) {
    CarInsideBuildingResult result;
    const uint16_t y_deviation = input.y_deviation;
    if (y_deviation > kBuildingDeviationLimit) {
        result.arm = CarInsideBuildingArm::DeviationOutOfRange;
        result.compare_lhs = y_deviation;
        result.compare_rhs = kBuildingDeviationLimit;
        return result;
    }

    result.relative_z = building_relative_z(input.z);
    result.relative_z_remainder = building_relative_z_remainder(input.z);
    const uint16_t slab_type =
        static_cast<uint16_t>(input.slab & kBuildingTypeMask);
    const uint16_t deviation_word_offset =
        static_cast<uint16_t>(y_deviation << 1);

    switch (slab_type) {
    case kTunnelSlab: {
        result.arm = CarInsideBuildingArm::Tunnel;
        result.bx_written = true;
        result.bx = deviation_word_offset;
        const uint16_t min_z = read_min_tunnel_z(y_deviation);
        result.compare_lhs = result.relative_z;
        result.compare_rhs = min_z;
        if (result.relative_z >= min_z) return result;

        result.second_test = true;
        const uint16_t max_z = read_max_tunnel_z(y_deviation);
        result.compare_rhs = max_z;
        result.value = result.relative_z >= max_z ? 1 : 0;
        return result;
    }

    case kWallSlab:
        result.arm = CarInsideBuildingArm::Wall;
        result.compare_lhs = input.z;
        result.compare_rhs = kRoofHeight;
        result.value = input.z < kRoofHeight ? 1 : 0;
        return result;

    case kArchSlab:
        result.arm = CarInsideBuildingArm::Arch;
        result.compare_lhs = input.z;
        result.compare_rhs = kRoofHeight;
        if (input.z >= kRoofHeight) return result;

        result.second_test = true;
        result.bx_written = true;
        result.bx = deviation_word_offset;
        result.compare_lhs = result.relative_z;
        result.compare_rhs = read_max_tunnel_z(y_deviation);
        result.value = result.relative_z >= result.compare_rhs ? 1 : 0;
        return result;

    case kDoubleWallSlab:
        result.arm = CarInsideBuildingArm::DoubleWall;
        result.compare_lhs = input.z;
        result.compare_rhs = kDoubleRoofHeight;
        result.value = input.z < kDoubleRoofHeight ? 1 : 0;
        return result;

    case kDoubleArchSlab:
        result.arm = CarInsideBuildingArm::DoubleArch;
        result.compare_lhs = input.z;
        result.compare_rhs = kDoubleRoofHeight;
        if (input.z >= kDoubleRoofHeight) return result;

        result.second_test = true;
        result.bx_written = true;
        result.bx = deviation_word_offset;
        result.compare_lhs = result.relative_z;
        result.compare_rhs = read_max_tunnel_z(y_deviation);
        result.value = result.relative_z >= result.compare_rhs ? 1 : 0;
        return result;

    default:
        // 172B: after the slab-type chain, AX still contains the type and
        // FLAGS come from the final comparison with 0x0500.
        result.arm = CarInsideBuildingArm::DefaultType;
        result.value = slab_type;
        result.compare_lhs = slab_type;
        result.compare_rhs = kDoubleArchSlab;
        return result;
    }
}

inline CarInsideBuildingResult car_inside_building(
    const CarInsideBuildingInput& input,
    const CarInsideBuildingBounds& bounds) {
    return car_inside_building(
        input,
        [&](uint16_t) { return bounds.max_tunnel_z; },
        [&](uint16_t) { return bounds.min_tunnel_z; });
}

static_assert(building_relative_z(0x2200) == 0);
static_assert(building_relative_z(0x2800) == 12);
static_assert(building_relative_z_remainder(0x287F) == 0x7F);

} // namespace skyroads
