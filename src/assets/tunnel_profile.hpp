// Immutable target tunnel/arch collision profile.
//
// These are the 38 words read by the target at DS:004C and DS:0098.  The
// detached gameplay and renderer layers share this one typed representation;
// callers no longer need machine-memory callbacks for shipped data.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace skyroads {

inline constexpr std::size_t kTunnelProfileSegments = 38;

struct TunnelProfile {
    std::array<uint16_t, kTunnelProfileSegments> maximum_height{{
        16, 16, 16, 16, 15, 14, 13, 11, 8, 7,
        6, 5, 3, 3, 3, 3, 3, 3, 2, 1,
        0, 0, 0, 0, 0, 0, 1, 2, 3, 3,
        3, 3, 3, 3, 5, 6, 7, 8,
    }};
    std::array<uint16_t, kTunnelProfileSegments> minimum_height{{
        32, 32, 32, 32, 32, 32, 32, 32, 32, 32,
        32, 32, 32, 32, 32, 32, 32, 31, 31, 31,
        31, 31, 30, 30, 30, 29, 29, 29, 28, 27,
        26, 25, 24, 22, 20, 18, 17, 14,
    }};

    constexpr uint16_t maximum(std::size_t segment) const {
        return segment < maximum_height.size()
            ? maximum_height[segment]
            : throw std::out_of_range(
                  "tunnel profile segment is out of range");
    }

    constexpr uint16_t minimum(std::size_t segment) const {
        return segment < minimum_height.size()
            ? minimum_height[segment]
            : throw std::out_of_range(
                  "tunnel profile segment is out of range");
    }
};

inline constexpr TunnelProfile kTargetTunnelProfile{};

static_assert(kTargetTunnelProfile.maximum(0) == 16);
static_assert(kTargetTunnelProfile.maximum(20) == 0);
static_assert(kTargetTunnelProfile.minimum(0) == 32);
static_assert(kTargetTunnelProfile.minimum(37) == 14);

} // namespace skyroads
