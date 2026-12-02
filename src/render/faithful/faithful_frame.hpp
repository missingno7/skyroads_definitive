// Detached composition of SkyRoads' complete 320x200 indexed gameplay frame.
//
// The playfield is delegated to the target-proven faithful_video renderer.
// This layer owns the remaining 62 dashboard rows, the shaped dashboard edge
// already present in the 138-row background, all dynamic gauges, the distance
// strip, gravity digits, jump-adjust indicator, warning lamps, and the complete
// 256-entry gameplay palette.  Cold rendering can reconstruct a frame from
// immutable assets and semantic state.  Imported continuation uses the
// separate stateful composition overload so the original VGA staging page,
// visible page, copydif history, masks, and delta-painted gauges remain part
// of the native presentation state.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include "faithful_video.hpp"
#include "gameplay_core.hpp"
#include "gameplay_visual_assets.hpp"

namespace skyroads {

inline constexpr std::size_t kFaithfulDashboardY = 138;
inline constexpr std::size_t kFaithfulDashboardRows =
    kFaithfulHeight - kFaithfulDashboardY;
inline constexpr std::size_t kFaithfulSpeedDivisions = 34;
inline constexpr std::size_t kFaithfulOxygenDivisions = 10;
inline constexpr std::size_t kFaithfulFuelDivisions = 10;
inline constexpr std::size_t kFaithfulDistanceDivisions = 29;
inline constexpr uint16_t kFaithfulWarningBlinkPeriod = 9;

struct FaithfulHudState {
    int32_t forward_velocity = 0;
    int32_t jump_velocity_adjustment = 0;
    uint16_t oxygen = kMaxOxy;
    uint16_t fuel = kMaxFuel;
    uint32_t track_position = kGameplayStart;
    uint16_t road_length = 0;
    uint16_t gravity = 8;
    uint16_t current_jump_adjusted = 0;
    CrashType crash = CrashType::None;
    uint16_t clock = 0;
};

struct FaithfulFrameInput {
    std::size_t world = 0;
    LevelPalette road_palette{};

    uint16_t screen_x = 256;
    uint16_t road_phase = 24;
    uint16_t screen_z = 80;
    uint16_t shadow_height = 0;
    bool all_screen = false;
    FaithfulRoadBytes road{};
    std::size_t ship_frame = 0;

    FaithfulHudState hud{};
};

struct FaithfulFrameResult {
    IndexedFrame pixels{};
    GameplayPalette palette{};
    FaithfulVideoResult playfield{};
    std::size_t ship_frame = 0;

    // Unwrapped logical presentation coordinates. The faithful VGA painter
    // still owns its uint16 offset and wrap semantics, while the enhanced
    // renderer needs the original signed screen rectangle so a sprite can
    // continue into widescreen space and clip only at the real window edge.
    float native_ship_x = 0.0f;
    float native_ship_y = 0.0f;
    float native_shadow_x = 0.0f;
    float native_shadow_y = 0.0f;

    uint16_t speed_divisions = 0;
    uint16_t oxygen_divisions = 0;
    uint16_t fuel_divisions = 0;
    uint16_t distance_divisions = 0;
    bool warning_lit = false;
};

namespace faithful_frame_detail {

inline constexpr uint8_t kDistanceColor =
    kDashboardPaletteBase + 4;
inline constexpr uint8_t kGlyphColor1 =
    kDashboardPaletteBase + 5;
inline constexpr uint8_t kGlyphColor2 =
    kDashboardPaletteBase + 6;
inline constexpr uint8_t kWarningColor1 =
    kDashboardPaletteBase + 7;
inline constexpr uint8_t kWarningColor2 =
    kDashboardPaletteBase + 8;

inline constexpr std::array<
    std::array<const char*, 5>, 10> kDigitRows{{
    {{"0000", "0220", "0110", "0220", "0000"}},
    {{"1110", "1220", "1110", "1220", "1110"}},
    {{"0000", "1220", "0000", "0221", "0000"}},
    {{"0000", "1220", "0000", "1220", "0000"}},
    {{"0110", "0220", "0000", "1220", "1110"}},
    {{"0000", "0221", "0000", "1220", "0000"}},
    {{"0111", "0221", "0000", "0220", "0000"}},
    {{"0000", "1220", "1110", "1220", "1110"}},
    {{"0000", "0220", "0000", "0220", "0000"}},
    {{"0000", "0220", "0000", "1220", "1110"}},
}};

// These binary silhouettes were independently recovered from target
// framebuffer effects.  A one means dashboard colour 98 and a zero means
// palette index zero.  Keeping the semantic states separate avoids carrying
// the target's writable data table into the product model.
inline constexpr std::array<
    std::array<const char*, 5>, 2> kAdjustRows{{
    {{
        "11111010001101111000011111",
        "11111010110101111011111111",
        "11111010110101111000111111",
        "11111010110101111011111111",
        "11111010001100001000011111",
    }},
    {{
        "01000111111101101000010000",
        "01011011111101101011110111",
        "01011011111101101000010001",
        "01011011111101101111010111",
        "01011011111100001000010000",
    }},
}};

inline uint16_t speed_divisions(const FaithfulHudState& state) {
    constexpr int32_t divisor =
        kMaximumForwardVelocity /
        static_cast<int32_t>(kFaithfulSpeedDivisions);
    const int32_t effective =
        gameplay_detail::subtract_i32(
            state.forward_velocity,
            state.jump_velocity_adjustment);
    const int32_t signed_result = effective / divisor;
    uint16_t result =
        static_cast<uint16_t>(
            static_cast<uint32_t>(signed_result));
    if (result > kFaithfulSpeedDivisions) {
        result = static_cast<uint16_t>(
            kFaithfulSpeedDivisions);
    }
    return result;
}

inline uint16_t resource_divisions(
    uint16_t value, uint16_t maximum,
    std::size_t divisions) {
    const uint16_t step =
        static_cast<uint16_t>(maximum / divisions);
    const uint16_t rounded =
        static_cast<uint16_t>(
            value + static_cast<uint16_t>(step - 1u));
    uint16_t result = static_cast<uint16_t>(rounded / step);
    if (result > divisions) {
        result = static_cast<uint16_t>(divisions);
    }
    return result;
}

inline uint16_t distance_divisions(
    const FaithfulHudState& state) {
    if (state.road_length <= 3) {
        throw std::invalid_argument(
            "faithful HUD road length must exceed the start row");
    }
    const uint32_t road_extent =
        static_cast<uint32_t>(state.road_length) << 16;
    const uint32_t span =
        static_cast<uint32_t>(road_extent - kGameplayStart);
    const uint32_t step =
        span /
        static_cast<uint32_t>(
            kFaithfulDistanceDivisions + 1u);
    if (step == 0) {
        throw std::invalid_argument(
            "faithful HUD distance step is zero");
    }
    const uint32_t travelled =
        static_cast<uint32_t>(
            state.track_position - kGameplayStart);
    uint16_t result =
        static_cast<uint16_t>(travelled / step);
    if (result > kFaithfulDistanceDivisions) {
        result = static_cast<uint16_t>(
            kFaithfulDistanceDivisions);
    }
    return result;
}

inline void draw_digit(
    IndexedFrame& frame, std::size_t x,
    std::size_t y, unsigned digit) {
    if (digit >= kDigitRows.size() ||
        x + 4u > kFaithfulWidth ||
        y + 5u > kFaithfulHeight) {
        throw std::out_of_range(
            "faithful HUD digit geometry is out of range");
    }
    for (std::size_t row = 0; row != 5; ++row) {
        for (std::size_t column = 0; column != 4; ++column) {
            const char sample = kDigitRows[digit][row][column];
            uint8_t colour = 0;
            if (sample == '1') {
                colour = kGlyphColor1;
            } else if (sample == '2') {
                colour = kGlyphColor2;
            }
            frame[(y + row) * kFaithfulWidth + x + column] =
                colour;
        }
    }
}

inline void draw_number(
    IndexedFrame& frame, std::size_t x,
    std::size_t y, uint16_t value, std::size_t digits) {
    if (digits == 0 || digits > 5 ||
        x + digits * 5u > kFaithfulWidth) {
        throw std::out_of_range(
            "faithful HUD number geometry is out of range");
    }
    constexpr std::array<uint16_t, 5> powers{{
        1, 10, 100, 1000, 10000,
    }};
    uint16_t remaining = value;
    for (std::size_t index = 0;
         index < digits && (remaining != 0 || index == 0);
         ++index) {
        const unsigned digit =
            static_cast<unsigned>(
                (remaining / powers[index]) % 10u);
        draw_digit(
            frame,
            x + (digits - index - 1u) * 5u,
            y,
            digit);
        remaining = static_cast<uint16_t>(
            remaining -
            static_cast<uint16_t>(
                digit * powers[index]));
    }
}

inline void fill_distance_division(
    IndexedFrame& frame, std::size_t division) {
    if (division >= kFaithfulDistanceDivisions) {
        throw std::out_of_range(
            "faithful distance division is out of range");
    }
    const std::size_t x = 42u + division;
    std::size_t y = 143;
    const uint8_t original =
        frame[y * kFaithfulWidth + x];
    while (y != 0 &&
           frame[y * kFaithfulWidth + x] == original) {
        --y;
    }
    if (y == 0 &&
        frame[y * kFaithfulWidth + x] == original) {
        throw std::runtime_error(
            "faithful distance strip has no upper boundary");
    }
    ++y;
    while (y < kFaithfulHeight &&
           frame[y * kFaithfulWidth + x] == original) {
        frame[y * kFaithfulWidth + x] = kDistanceColor;
        ++y;
    }
}

inline void exchange_colors(
    IndexedFrame& frame, std::size_t x,
    std::size_t y, std::size_t width,
    std::size_t height, uint8_t first,
    uint8_t second) {
    if (x + width > kFaithfulWidth ||
        y + height > kFaithfulHeight) {
        throw std::out_of_range(
            "faithful HUD warning rectangle is out of range");
    }
    for (std::size_t row = y; row != y + height; ++row) {
        for (std::size_t column = x;
             column != x + width; ++column) {
            uint8_t& pixel =
                frame[row * kFaithfulWidth + column];
            if (pixel == first) {
                pixel = second;
            } else if (pixel == second) {
                pixel = first;
            }
        }
    }
}

inline void draw_adjust_indicator(
    IndexedFrame& frame, uint16_t adjusted) {
    const std::size_t state = adjusted == 0 ? 0u : 1u;
    constexpr std::size_t x = 203;
    constexpr std::size_t y = 156;
    for (std::size_t row = 0; row != 5; ++row) {
        for (std::size_t column = 0; column != 26; ++column) {
            frame[(y + row) * kFaithfulWidth + x + column] =
                kAdjustRows[state][row][column] == '0'
                    ? uint8_t{0}
                    : kGlyphColor2;
        }
    }
}

inline constexpr bool warning_lit(
    const FaithfulHudState& state) {
    return (state.crash == CrashType::OxygenOut ||
            state.crash == CrashType::FuelOut) &&
           state.clock % kFaithfulWarningBlinkPeriod >
               kFaithfulWarningBlinkPeriod / 2u;
}

inline void paint_dashboard(
    IndexedFrame& frame,
    const GameplayVisualAssets& assets,
    const FaithfulHudState& state,
    FaithfulFrameResult& result) {
    result.speed_divisions = speed_divisions(state);
    result.oxygen_divisions =
        resource_divisions(
            state.oxygen, kMaxOxy,
            kFaithfulOxygenDivisions);
    result.fuel_divisions =
        resource_divisions(
            state.fuel, kMaxFuel,
            kFaithfulFuelDivisions);
    result.distance_divisions =
        distance_divisions(state);

    for (std::size_t division = 0;
         division != result.speed_divisions; ++division) {
        assets.paint_speed(frame, division, true);
    }
    for (std::size_t division = 0;
         division != result.oxygen_divisions; ++division) {
        assets.paint_oxygen(frame, division, true);
    }
    for (std::size_t division = 0;
         division != result.fuel_divisions; ++division) {
        assets.paint_fuel(frame, division, true);
    }

    for (std::size_t division = 0;
         division != result.distance_divisions; ++division) {
        fill_distance_division(frame, division);
    }

    draw_number(
        frame, 96, 156,
        static_cast<uint16_t>(
            static_cast<uint16_t>(
                state.gravity - uint16_t{3}) *
            uint16_t{100}),
        4);
    draw_adjust_indicator(
        frame, state.current_jump_adjusted);

    result.warning_lit = warning_lit(state);
    if (result.warning_lit &&
        state.crash == CrashType::OxygenOut) {
        exchange_colors(
            frame, 160, 161, 7, 7,
            kWarningColor1, kWarningColor2);
    }
    if (result.warning_lit &&
        state.crash == CrashType::FuelOut) {
        exchange_colors(
            frame, 155, 169, 16, 5,
            kWarningColor1, kWarningColor2);
    }
}

// display_controls() as game.c runs it on the visible page: from the
// previous frame's dashboard, paint only what changed since then.
inline void paint_dashboard_changes(
    IndexedFrame& frame,
    const GameplayVisualAssets& assets,
    const FaithfulHudState& state,
    FaithfulDashboardMemory& memory,
    FaithfulFrameResult& result) {
    result.speed_divisions = speed_divisions(state);
    result.oxygen_divisions =
        resource_divisions(state.oxygen, kMaxOxy, kFaithfulOxygenDivisions);
    result.fuel_divisions =
        resource_divisions(state.fuel, kMaxFuel, kFaithfulFuelDivisions);
    result.distance_divisions = distance_divisions(state);
    const bool blink_on =
        state.clock % kFaithfulWarningBlinkPeriod > kFaithfulWarningBlinkPeriod / 2u;

    const auto segments = [&](uint16_t now, uint16_t& before, auto paint) {
        const uint16_t low = std::min(now, before);
        const uint16_t high = std::max(now, before);
        for (std::size_t division = low; division != high; ++division)
            paint(division, now > before);
        before = now;
    };
    segments(result.speed_divisions, memory.speed, [&](std::size_t d, bool on) {
        assets.paint_speed(frame, d, on);
    });
    segments(result.oxygen_divisions, memory.oxygen, [&](std::size_t d, bool on) {
        assets.paint_oxygen(frame, d, on);
    });
    if (state.crash == CrashType::OxygenOut && blink_on != memory.blink_on) {
        exchange_colors(frame, 160, 161, 7, 7, kWarningColor1, kWarningColor2);
        memory.warning_exchanged = !memory.warning_exchanged;
    }
    segments(result.fuel_divisions, memory.fuel, [&](std::size_t d, bool on) {
        assets.paint_fuel(frame, d, on);
    });
    if (state.crash == CrashType::FuelOut && blink_on != memory.blink_on) {
        exchange_colors(frame, 155, 169, 16, 5, kWarningColor1, kWarningColor2);
        memory.warning_exchanged = !memory.warning_exchanged;
    }
    for (std::size_t division = memory.distance;
         division < result.distance_divisions; ++division) {
        fill_distance_division(frame, division);
    }
    memory.distance = result.distance_divisions;
    if (memory.adjusting != state.current_jump_adjusted)
        draw_adjust_indicator(frame, state.current_jump_adjusted);
    memory.adjusting = state.current_jump_adjusted;
    memory.blink_on = blink_on;
    result.warning_lit = memory.warning_exchanged;
}

} // namespace faithful_frame_detail

inline FaithfulFrameResult render_faithful_frame(
    const TrekArchive& trek,
    const GameplayVisualAssets& assets,
    const FaithfulFrameInput& input) {
    if (input.world >= kGameplayWorldCount) {
        throw std::out_of_range(
            "faithful frame world index is out of range");
    }
    if (input.ship_frame >= kShipFrameCount) {
        throw std::out_of_range(
            "faithful frame ship index is out of range");
    }

    FaithfulFrameResult result;
    result.pixels = assets.base_frame(input.world);
    result.palette =
        assets.palette(input.road_palette, input.world);
    const IndexedShipFrame ship =
        assets.ship_frame(input.ship_frame);
    result.ship_frame = input.ship_frame;
    const FaithfulVideoInput video{
        input.screen_x,
        input.road_phase,
        input.screen_z,
        input.shadow_height,
        input.all_screen,
        result.pixels.data(),
        kFaithfulVideoBytes,
        input.road,
        ship.pixels.data(),
        ship.pixels.size(),
    };
    result.playfield = render_faithful_video(trek, video);
    std::copy(
        result.playfield.pixels.begin(),
        result.playfield.pixels.end(),
        result.pixels.begin());

    faithful_frame_detail::paint_dashboard(
        result.pixels, assets, input.hud, result);
    return result;
}

inline void present_faithful_dashboard(
    IndexedFrame& pixels,
    const GameplayVisualAssets& assets,
    const FaithfulHudState& hud,
    FaithfulVgaPresentationState& presentation,
    FaithfulFrameResult& result);

inline FaithfulFrameResult render_faithful_frame_presented(
    const TrekArchive& trek,
    const GameplayVisualAssets& assets,
    const FaithfulFrameInput& input,
    FaithfulVgaPresentationState& presentation) {
    if (input.world >= kGameplayWorldCount) {
        throw std::out_of_range(
            "faithful frame world index is out of range");
    }
    if (input.ship_frame >= kShipFrameCount) {
        throw std::out_of_range(
            "faithful frame ship index is out of range");
    }

    FaithfulFrameResult result;
    // copydif owns the 320x138 playfield; the dashboard below it keeps what
    // display_controls() painted on earlier frames of the road.
    result.pixels = assets.base_frame(input.world);
    result.palette =
        assets.palette(input.road_palette, input.world);
    const IndexedShipFrame ship =
        assets.ship_frame(input.ship_frame);
    result.ship_frame = input.ship_frame;
    const IndexedFrame background =
        assets.base_frame(input.world);
    const FaithfulVideoInput video{
        input.screen_x,
        input.road_phase,
        input.screen_z,
        input.shadow_height,
        input.all_screen,
        background.data(),
        background.size(),
        input.road,
        ship.pixels.data(),
        ship.pixels.size(),
    };
    result.playfield =
        render_faithful_video_presented(
            trek, video, presentation);
    std::copy(
        result.playfield.pixels.begin(),
        result.playfield.pixels.end(),
        result.pixels.begin());

    present_faithful_dashboard(result.pixels, assets, input.hud, presentation, result);
    return result;
}

// One frame's display_controls() on the presented dashboard (the rows below
// the playfield): on a road's first frame the clean dashboard with its gravity
// reading, later what the page already shows plus what changed since.
inline void present_faithful_dashboard(
    IndexedFrame& pixels,
    const GameplayVisualAssets& assets,
    const FaithfulHudState& hud,
    FaithfulVgaPresentationState& presentation,
    FaithfulFrameResult& result) {
    FaithfulDashboardMemory& memory = presentation.dashboard;
    if (!memory.started) {
        // The road's clean dashboard with its gravity reading; the gauges
        // then fill from zero, as after game()'s reset.
        memory = FaithfulDashboardMemory{};
        memory.started = true;
        faithful_frame_detail::draw_number(
            pixels, 96, 156,
            static_cast<uint16_t>(static_cast<uint16_t>(hud.gravity - uint16_t{3}) * uint16_t{100}),
            4);
    } else {
        const std::size_t first = kFaithfulVideoBytes;
        std::copy(presentation.visible_pixels.begin() + static_cast<std::ptrdiff_t>(first),
                  presentation.visible_pixels.end(),
                  pixels.begin() + static_cast<std::ptrdiff_t>(first));
    }
    faithful_frame_detail::paint_dashboard_changes(pixels, assets, hud, memory, result);
}

// A frame that is not shown (a replay passing over ticks): only the dashboard
// advances, so the gauges keep the history they would have had.
inline void advance_faithful_dashboard(
    const GameplayVisualAssets& assets,
    const FaithfulHudState& hud,
    FaithfulVgaPresentationState& presentation) {
    IndexedFrame pixels{};
    std::copy(presentation.visible_pixels.begin(), presentation.visible_pixels.end(), pixels.begin());
    FaithfulFrameResult scratch;
    present_faithful_dashboard(pixels, assets, hud, presentation, scratch);
    std::copy(pixels.begin(), pixels.end(), presentation.visible_pixels.begin());
}

inline void commit_faithful_presented_frame(
    FaithfulVgaPresentationState& presentation,
    const IndexedFrame& frame) {
    std::copy(
        frame.begin(),
        frame.end(),
        presentation.visible_pixels.begin());
}

static_assert(kFaithfulDashboardRows == 62);
static_assert(kFaithfulSpeedDivisions == 34);
static_assert(kFaithfulDistanceDivisions == 29);
static_assert(
    faithful_frame_detail::kWarningColor2 == 100);

} // namespace skyroads
