// SkyRoads — deterministic sound-effect requests emitted by gameplay.
//
// These values are the selector words passed to the original 1010:03C2 sound
// dispatcher.  The semantic gameplay layer emits them as data; it does not
// call guest code, emulate an audio device, or depend on PortForge.
#pragma once

#include <cstdint>

namespace skyroads {

enum class SfxEvent : uint8_t {
    Explosion = 0,
    Bounce = 1,
    Push = 2,
    FuelOut = 3,
    Supplies = 4,
};

inline constexpr uint16_t sfx_selector(SfxEvent event) {
    return static_cast<uint16_t>(event);
}

} // namespace skyroads
