// Pointer-independent native continuation contract.
//
// Development projectors may construct this state from an Oracle checkpoint,
// but it contains only semantic product state.  It deliberately contains no
// CPU registers, guest addresses, stack frames, DOS handles, VM devices, or
// PortForge types.  Import is supported only at the named logical boundary.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "faithful_video.hpp"
#include "gameplay_session.hpp"

namespace skyroads {

inline constexpr std::uint32_t kNativeImportStateVersion = 3;

enum class NativeImportPhase : std::uint8_t {
    // The DOS display_controls call has returned at 1010:22F8.  The visible
    // page is complete, but the following wait/page switch and get_controls
    // have not happened yet.  The host input adapter must provide the next
    // sample at that upcoming get_controls boundary.  The guest control
    // globals still contain the previous sample and are deliberately not
    // part of this import contract.
    AfterDisplayControls = 0,
};

struct NativeImportState {
    std::uint32_t version = kNativeImportStateVersion;
    std::size_t playable_level = 0;
    NativeImportPhase phase = NativeImportPhase::AfterDisplayControls;
    std::uint8_t timer_count = 0;
    std::uint16_t visible_page = 0;
    GameplayControlDevice control_device =
        GameplayControlDevice::Keyboard;
    GameplayConfig config{};
    GameplaySession session{};

    // The original renderer is stateful.  VgaBuf, the meaningful A000 page,
    // copydif coordinates, and both mask tails are therefore semantic
    // continuation state rather than verifier-only screenshot data.
    FaithfulVgaPresentationState faithful_vga{};

    // The original HUD widgets are delta-painted.  These counters accompany
    // the one visible-page copy above; dashboard pixels are not duplicated.
    std::uint16_t displayed_speed = 0;
    std::uint16_t displayed_oxygen = 0;
    std::uint16_t displayed_fuel = 0;
};

} // namespace skyroads
