// Detached, indexed-colour implementation of SkyRoads' `video` world frame.
//
// The target routine renders a 320x138 playfield.  It first restores that
// playfield from Background_Seg, draws eleven depth rows of TREKDAT geometry,
// inserts the 29x24 ship between the two ground-row projections, and finally
// copies the completed playfield to the visible VGA page.  The stateful
// presenter below preserves the source renderer's two incremental `copydif`
// passes exactly; the stateless primitive remains available to focused
// geometry tests.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

#include "trek_archive.hpp"

namespace skyroads {

inline constexpr std::size_t kFaithfulVideoWidth = 320;
inline constexpr std::size_t kFaithfulVideoHeight = 138;
inline constexpr std::size_t kFaithfulVideoBytes =
    kFaithfulVideoWidth * kFaithfulVideoHeight;
inline constexpr std::size_t kFaithfulVisibleBytes =
    kFaithfulVideoWidth * 200u;
// VgaBuf line of the projection's first scanline in every release. The
// road is placed so its lowest scanline is VgaBuf's last line; see
// faithful_video_line0().
inline constexpr std::size_t kFaithfulVideoLine0 = 32;
inline constexpr std::size_t kFaithfulRoadRows = 11;
inline constexpr std::size_t kFaithfulRoadColumns = 7;
inline constexpr std::size_t kFaithfulGroundRow = 4;
inline constexpr std::size_t kFaithfulCarWidth = 29;
inline constexpr std::size_t kFaithfulCarHeight = 24;
inline constexpr std::size_t kFaithfulShadowHeight = 9;
inline constexpr std::size_t kFaithfulMaskHeight =
    kFaithfulCarHeight + kFaithfulShadowHeight;
inline constexpr std::size_t kFaithfulCarBytes =
    kFaithfulCarWidth * kFaithfulCarHeight;
inline constexpr std::size_t kFaithfulShadowBytes =
    kFaithfulCarWidth * kFaithfulShadowHeight;
inline constexpr std::size_t kFaithfulMaskBytes =
    kFaithfulCarWidth * kFaithfulMaskHeight;

inline constexpr int kFaithfulMinX = 110;
inline constexpr int kFaithfulMaxX = 429;
inline constexpr int kFaithfulGroundZ = 80;
inline constexpr int kFaithfulMinZ = 20;
inline constexpr int kFaithfulMaxZ = 157;
inline constexpr int kFaithfulShadowZDifference = 8;
inline constexpr int kFaithfulShadowStep = 5;

struct FaithfulRoadBytes {
    // `origin` is the index in `data` corresponding to Road_Dat+0.  It lets a
    // caller expose guard rows before the level without manufacturing a
    // machine-sized address space.  Bytes outside the supplied view are
    // target-compatible empty road.
    const uint8_t* data = nullptr;
    std::size_t size = 0;
    std::ptrdiff_t origin = 0;

    uint8_t read(std::ptrdiff_t road_offset) const {
        const std::ptrdiff_t index = origin + road_offset;
        if (index < 0 ||
            static_cast<std::size_t>(index) >= size) {
            return 0;
        }
        return data[index];
    }
};

struct FaithfulVideoInput {
    uint16_t x = 0;
    uint16_t y = 0;
    uint16_t z = 0;
    uint16_t shadow_height = 0;
    bool all_screen = false;

    const uint8_t* background = nullptr;
    std::size_t background_size = 0;
    FaithfulRoadBytes road;
    // CARS.LZS stores each pose in the exact column-major order consumed by
    // the target's VGA ship loop.
    const uint8_t* car = nullptr;
    std::size_t car_size = 0;
    // carmask clears 478 words, not all 957 bytes.  The final byte is an
    // independent persistent target byte.
    uint8_t car_mask_tail = 0;
    // vgashd leaves ShdOfs unchanged when no shadow silhouette is selected.
    uint16_t previous_shadow_offset = 0;
};

// What display_controls() (game.c) remembers between frames: it paints only
// the gauge segments, distance columns, jump-adjust lamp and warning colours
// that changed, onto the visible page. A segment that drops out is painted
// in the "off" colours, so it does not return to the clean dashboard
// picture. game() resets this memory at the start of every road
// (e_speed = e_oxy_disp = e_fuel_disp = e_distance = e_fuelout_blink_on = 0,
// e_adjusting = 0xFFFF).
struct FaithfulDashboardMemory {
    bool started = false;
    uint16_t speed = 0;
    uint16_t oxygen = 0;
    uint16_t fuel = 0;
    uint16_t distance = 0;
    uint16_t adjusting = 0xFFFF;
    bool blink_on = false;
    // The warning lamp's two colours are currently exchanged.
    bool warning_exchanged = false;
};

struct FaithfulVgaPresentationState {
    // The dashboard rows of visible_pixels as display_controls() left them.
    FaithfulDashboardMemory dashboard{};
    bool initialized = false;
    uint16_t last_road_phase = 0;
    uint16_t last_car_offset = 0;
    uint16_t last_shadow_offset = 0;
    uint8_t current_car_mask_tail = 0;
    std::array<uint8_t, kFaithfulMaskBytes> last_car_mask{};
    // The source allocates VgaBuf as exactly 44,160 bytes.  Importing the
    // unused remainder of its guest segment would capture unrelated DOS
    // allocations, so the native continuation boundary deliberately exposes
    // only this meaningful object.
    std::array<uint8_t, kFaithfulVideoBytes> staging_pixels{};
    // A000 has a meaningful 320x200 page: the stateful copier owns the
    // 320x138 playfield while the dashboard remains a separate concern.
    std::array<uint8_t, kFaithfulVisibleBytes> visible_pixels{};
};

struct FaithfulProjectedSpan {
    uint16_t x0 = 0;
    uint16_t x1 = 0;
    uint16_t y = 0;
};

struct FaithfulProjectedPrimitive {
    uint8_t palette_index = 0;
    std::vector<FaithfulProjectedSpan> spans;
};

struct FaithfulVideoResult {
    std::array<uint8_t, kFaithfulVideoBytes> pixels{};
    // VgaBuf line of the projection's first scanline (faithful_video_line0).
    std::size_t line0 = kFaithfulVideoLine0;
    // 0 = clipped/occluded, 1 = drawable, 2 = a ship/shadow pixel was drawn.
    // Retained because it is target state used by the incremental copier.
    std::array<uint8_t, kFaithfulMaskBytes> car_mask{};
    uint16_t car_offset = 0;
    uint16_t shadow_offset = 0;
    // Semantic TREKDAT painter stream. This is produced from the same
    // decoded shapes and dispatch order as the indexed raster, without
    // reading pixels back from that raster.
    std::vector<FaithfulProjectedPrimitive> projected_primitives;
    std::size_t ship_draw_order =
        std::numeric_limits<std::size_t>::max();
};

namespace faithful_video_detail {

inline uint8_t vga_colour(uint8_t colour, bool right) {
    if (colour <= 30) return colour;
    if (colour <= 45) {
        return right ? static_cast<uint8_t>(colour + 15) : colour;
    }
    if (colour <= 60) return right ? 0 : colour;
    switch (colour) {
    case 61:
    case 62:
    case 65:
    case 66:
    case 67:
        return colour;
    case 63:
        return right ? 64 : 63;
    case 64:
        return right ? 0 : 64;
    case 68:
        return right ? 70 : 71;
    case 69:
        return right ? 69 : 70;
    case 70:
        return right ? 68 : 69;
    case 71:
        return right ? 69 : 68;
    case 72:
        return right ? 70 : 69;
    case 73:
        return right ? 71 : 70;
    default:
        // TREKDAT rejects palette selectors above 73.  Dynamic road colours
        // are nibble-derived and therefore cannot reach this arm.
        throw std::out_of_range("faithful video colour is out of range");
    }
}

inline void paint_shape(
    FaithfulVideoResult& output, const TrekShape& shape,
    bool right, uint8_t logical_colour) {
    const uint8_t colour = vga_colour(logical_colour, right);
    FaithfulProjectedPrimitive primitive;
    primitive.palette_index = colour;
    std::uint32_t center =
        static_cast<std::uint32_t>(shape.first_scanline_center) +
        static_cast<std::uint32_t>(
            output.line0 * kFaithfulVideoWidth);
    for (const TrekSpan span : shape.spans) {
        const std::int32_t y = static_cast<std::int32_t>(
            center / kFaithfulVideoWidth);
        const std::int32_t x0 = !right
            ? static_cast<std::int32_t>(
                  center % kFaithfulVideoWidth) -
                  static_cast<std::int32_t>(span.outer_offset)
            : static_cast<std::int32_t>(
                  center % kFaithfulVideoWidth) - 1 +
                  static_cast<std::int32_t>(span.outer_offset) -
                  static_cast<std::int32_t>(span.length) + 1;
        const std::int32_t x1 =
            x0 + static_cast<std::int32_t>(span.length);
        if (y >= 0 &&
            y < static_cast<std::int32_t>(kFaithfulVideoHeight) &&
            x1 > 0 &&
            x0 < static_cast<std::int32_t>(kFaithfulVideoWidth)) {
            primitive.spans.push_back({
                static_cast<uint16_t>(std::max<std::int32_t>(0, x0)),
                static_cast<uint16_t>(std::min<std::int32_t>(
                    static_cast<std::int32_t>(kFaithfulVideoWidth), x1)),
                static_cast<uint16_t>(y),
            });
        }
        if (!right) {
            const std::int32_t begin =
                static_cast<std::int32_t>(center) -
                static_cast<std::int32_t>(span.outer_offset);
            for (std::uint32_t pixel = 0;
                 pixel < span.length; ++pixel) {
                const std::int32_t offset =
                    begin + static_cast<std::int32_t>(pixel);
                if (offset >= 0 &&
                    static_cast<std::size_t>(offset) <
                        output.pixels.size()) {
                    output.pixels[static_cast<std::size_t>(offset)] =
                        colour;
                }
            }
        } else {
            const std::int32_t end =
                static_cast<std::int32_t>(center) - 1 +
                static_cast<std::int32_t>(span.outer_offset);
            for (std::uint32_t pixel = 0;
                 pixel < span.length; ++pixel) {
                const std::int32_t offset =
                    end - static_cast<std::int32_t>(pixel);
                if (offset >= 0 &&
                    static_cast<std::size_t>(offset) <
                        output.pixels.size()) {
                    output.pixels[static_cast<std::size_t>(offset)] =
                        colour;
                }
            }
        }
        center += kFaithfulVideoWidth;
    }
    if (!primitive.spans.empty()) {
        output.projected_primitives.push_back(
            std::move(primitive));
    }
}

inline void paint_shape(
    FaithfulVideoResult& output, const TrekPhase& phase,
    std::size_t row, std::size_t half_column,
    TrekElement element, bool right) {
    const TrekShape& shape =
        phase.shape(row, half_column, element);
    paint_shape(
        output, shape, right, shape.palette_index);
}

inline void paint_shape(
    FaithfulVideoResult& output, const TrekPhase& phase,
    std::size_t row, std::size_t half_column,
    TrekElement element, bool right, uint8_t colour) {
    paint_shape(
        output, phase.shape(row, half_column, element),
        right, colour);
}

inline uint8_t road_byte(
    const FaithfulVideoInput& input, std::ptrdiff_t offset) {
    return input.road.read(offset);
}

inline uint8_t deck(
    const FaithfulVideoInput& input, std::ptrdiff_t offset) {
    return static_cast<uint8_t>(road_byte(input, offset) & 0x0F);
}

inline uint8_t raised_colour(
    const FaithfulVideoInput& input, std::ptrdiff_t offset) {
    return static_cast<uint8_t>(road_byte(input, offset) >> 4);
}

inline uint8_t structure(
    const FaithfulVideoInput& input, std::ptrdiff_t offset) {
    // ElmDraw dispatch masks the current byte to its low nibble, but the
    // neighbour visibility tests in plate/wall/arch/tunnel compare the full
    // byte.  The upper flag bits therefore intentionally suppress faces.
    return road_byte(input, offset + 1);
}

inline std::ptrdiff_t side_offset(bool right) {
    return right ? -2 : 2;
}

inline void plate(
    FaithfulVideoResult& output, const FaithfulVideoInput& input,
    const TrekPhase& phase, std::size_t row,
    std::size_t half_column, bool right, std::ptrdiff_t road_offset) {
    const uint8_t colour = deck(input, road_offset);
    if (colour == 0) return;

    paint_shape(
        output, phase, row, half_column,
        TrekElement::PlateRoof, right, colour);
    if (deck(input, road_offset + side_offset(right)) == 0) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::PlateSide, right,
            static_cast<uint8_t>(colour + 30));
    }
    if (deck(
            input,
            road_offset -
                static_cast<std::ptrdiff_t>(
                    kFaithfulRoadColumns * 2)) == 0) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::PlateFront, right,
            static_cast<uint8_t>(colour + 15));
    }
}

inline uint8_t roof_colour(
    const FaithfulVideoInput& input, std::ptrdiff_t road_offset) {
    const uint8_t explicit_colour =
        raised_colour(input, road_offset);
    return explicit_colour == 0 ? 61 : explicit_colour;
}

inline void wall(
    FaithfulVideoResult& output, const FaithfulVideoInput& input,
    const TrekPhase& phase, std::size_t row,
    std::size_t half_column, bool right, std::ptrdiff_t road_offset) {
    plate(
        output, input, phase, row, half_column,
        right, road_offset);
    if (structure(
            input,
            road_offset -
                static_cast<std::ptrdiff_t>(
                    kFaithfulRoadColumns * 2)) < 2) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::WallFront, right);
    }
    paint_shape(
        output, phase, row, half_column,
        TrekElement::WallRoof, right,
        roof_colour(input, road_offset));
    if (structure(
            input, road_offset + side_offset(right)) < 2) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::WallSide, right);
    }
}

inline void arch(
    FaithfulVideoResult& output, const FaithfulVideoInput& input,
    const TrekPhase& phase, std::size_t row,
    std::size_t half_column, bool right, std::ptrdiff_t road_offset) {
    plate(
        output, input, phase, row, half_column,
        right, road_offset);
    const bool open_front =
        structure(
            input,
            road_offset -
                static_cast<std::ptrdiff_t>(
                    kFaithfulRoadColumns * 2)) < 2;
    if (open_front) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::Inside, right, 65);
    }
    paint_shape(
        output, phase, row, half_column,
        TrekElement::WallRoof, right,
        roof_colour(input, road_offset));
    if (structure(
            input, road_offset + side_offset(right)) < 2) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::WallSide, right);
    }
    if (open_front) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::ArchFrontLeft, right);
        paint_shape(
            output, phase, row, half_column,
            TrekElement::ArchFrontRight, right);
    }
}

inline void double_wall(
    FaithfulVideoResult& output, const FaithfulVideoInput& input,
    const TrekPhase& phase, std::size_t row,
    std::size_t half_column, bool right, std::ptrdiff_t road_offset) {
    plate(
        output, input, phase, row, half_column,
        right, road_offset);
    if (structure(
            input,
            road_offset -
                static_cast<std::ptrdiff_t>(
                    kFaithfulRoadColumns * 2)) < 2) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::WallFront, right);
    }
    if (structure(
            input, road_offset + side_offset(right)) < 2) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::WallSide, right);
    }
    paint_shape(
        output, phase, row, half_column,
        TrekElement::DoubleWallRoof, right,
        roof_colour(input, road_offset));
    if (structure(
            input, road_offset + side_offset(right)) < 4) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::DoubleWallSide, right);
    }
    if (structure(
            input,
            road_offset -
                static_cast<std::ptrdiff_t>(
                    kFaithfulRoadColumns * 2)) < 4) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::DoubleWallFront, right);
    }
}

inline void double_arch(
    FaithfulVideoResult& output, const FaithfulVideoInput& input,
    const TrekPhase& phase, std::size_t row,
    std::size_t half_column, bool right, std::ptrdiff_t road_offset) {
    plate(
        output, input, phase, row, half_column,
        right, road_offset);
    const uint8_t front_structure =
        structure(
            input,
            road_offset -
                static_cast<std::ptrdiff_t>(
                    kFaithfulRoadColumns * 2));
    if (front_structure < 2) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::Inside, right, 65);
    }
    if (structure(
            input, road_offset + side_offset(right)) < 2) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::WallSide, right);
    }
    if (front_structure < 2) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::ArchFrontLeft, right);
        paint_shape(
            output, phase, row, half_column,
            TrekElement::ArchFrontRight, right);
    }
    paint_shape(
        output, phase, row, half_column,
        TrekElement::DoubleWallRoof, right,
        roof_colour(input, road_offset));
    if (structure(
            input, road_offset + side_offset(right)) < 4) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::DoubleWallSide, right);
    }
    if (front_structure < 4) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::DoubleWallFront, right);
    }
}

inline void tunnel(
    FaithfulVideoResult& output, const FaithfulVideoInput& input,
    const TrekPhase& phase, std::size_t row,
    std::size_t half_column, bool right, std::ptrdiff_t road_offset) {
    plate(
        output, input, phase, row, half_column,
        right, road_offset);
    const bool open_front =
        structure(
            input,
            road_offset -
                static_cast<std::ptrdiff_t>(
                    kFaithfulRoadColumns * 2)) < 1;
    if (open_front) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::Inside, right, 67);
    }
    paint_shape(
        output, phase, row, half_column,
        TrekElement::TunnelRoof1, right);
    paint_shape(
        output, phase, row, half_column,
        TrekElement::TunnelRoof2, right);
    paint_shape(
        output, phase, row, half_column,
        TrekElement::TunnelRoof3, right);
    paint_shape(
        output, phase, row, half_column,
        TrekElement::TunnelRoof4, right);
    paint_shape(
        output, phase, row, half_column,
        TrekElement::TunnelRoof5, right);
    paint_shape(
        output, phase, row, half_column,
        TrekElement::TunnelRoof6, right);
    if (open_front) {
        paint_shape(
            output, phase, row, half_column,
            TrekElement::TunnelFrontLeft, right);
        paint_shape(
            output, phase, row, half_column,
            TrekElement::TunnelFrontRight, right);
    }
}

inline void road_element(
    FaithfulVideoResult& output, const FaithfulVideoInput& input,
    const TrekPhase& phase, std::size_t row,
    std::size_t half_column, bool right, std::ptrdiff_t road_offset) {
    switch (structure(input, road_offset) & 0x0Fu) {
    case 0:
        plate(
            output, input, phase, row, half_column,
            right, road_offset);
        break;
    case 1:
        tunnel(
            output, input, phase, row, half_column,
            right, road_offset);
        break;
    case 2:
        wall(
            output, input, phase, row, half_column,
            right, road_offset);
        break;
    case 3:
        arch(
            output, input, phase, row, half_column,
            right, road_offset);
        break;
    case 4:
        double_wall(
            output, input, phase, row, half_column,
            right, road_offset);
        break;
    case 5:
        double_arch(
            output, input, phase, row, half_column,
            right, road_offset);
        break;
    default:
        break;
    }
}

inline constexpr std::array<uint16_t, 138> make_x_limits() {
    std::array<uint16_t, 138> limits{};
    limits[129] = 89;
    limits[130] = 111;
    limits[131] = 123;
    limits[132] = 133;
    limits[133] = 138;
    limits[134] = 143;
    limits[135] = 148;
    limits[136] = 153;
    limits[137] = 158;
    return limits;
}

inline constexpr std::array<uint16_t, 138> kXLimits =
    make_x_limits();

// The five 29x9 target shadow silhouettes, represented as one 29-bit row
// mask apiece.  Bit x is column x.  This is the same static art-independent
// geometry the original embeds; it is not sourced from user assets.
inline constexpr std::array<std::array<uint32_t, 9>, 5>
    kShadowRows{{
        {{
            0x0007FE00u, 0x001FFF80u, 0x003FFFC0u,
            0x003FFFC0u, 0x001FFF80u, 0x00FFFFF0u,
            0x03FFFFFCu, 0x07FBFEFEu, 0x03F1FC7Cu,
        }},
        {{
            0x00000000u, 0x0001F800u, 0x001FFF80u,
            0x003FFFC0u, 0x001FFF80u, 0x00FFFFF0u,
            0x00FFFFF0u, 0x007DFDE0u, 0x00000000u,
        }},
        {{
            0x00000000u, 0x00000000u, 0x0003FC00u,
            0x000FFF00u, 0x0007FE00u, 0x003FFFC0u,
            0x001EFB80u, 0x00000000u, 0x00000000u,
        }},
        {{
            0x00000000u, 0x00000000u, 0x00000000u,
            0x0003FC00u, 0x0007FE00u, 0x000F7700u,
            0x00000000u, 0x00000000u, 0x00000000u,
        }},
        {{
            0x00000000u, 0x00000000u, 0x00000000u,
            0x00000000u, 0x0001F800u, 0x0003AC00u,
            0x00000000u, 0x00000000u, 0x00000000u,
        }},
    }};

inline int signed_word(uint16_t value) {
    return static_cast<int>(static_cast<int16_t>(value));
}

inline void build_car_mask(
    FaithfulVideoResult& output, const FaithfulVideoInput& input) {
    output.car_mask.fill(0);
    output.car_mask.back() = input.car_mask_tail;
    uint16_t vertical = input.z;
    int x_limit_index =
        (kFaithfulMaxZ - static_cast<int>(input.z));
    for (std::size_t row = 0;
         row < kFaithfulMaskHeight; ++row) {
        if (vertical >= kFaithfulMinZ &&
            vertical <= kFaithfulMaxZ &&
            x_limit_index >= 0 &&
            static_cast<std::size_t>(x_limit_index) <
                kXLimits.size()) {
            int begin = kFaithfulMinX;
            int end = kFaithfulMaxX + 1;
            const int limit = kXLimits[
                static_cast<std::size_t>(x_limit_index)];
            if (limit != 0) {
                const int left = kFaithfulMinX + 160 - limit;
                if (signed_word(input.x) >= left) {
                    begin = kFaithfulMinX + 160 + limit;
                }
                if (signed_word(input.x) < left) end = left;
            }

            int first = begin - signed_word(input.x);
            if (first < 0) first = 0;
            if (first < static_cast<int>(kFaithfulCarWidth)) {
                int count =
                    static_cast<int>(kFaithfulCarWidth) - first;
                int over =
                    signed_word(input.x) +
                    static_cast<int>(kFaithfulCarWidth) - end;
                if (over < 0) over = 0;
                count -= over;
                if (count > 0) {
                    for (int column = first;
                         column < first + count; ++column) {
                        output.car_mask[
                            row * kFaithfulCarWidth +
                            static_cast<std::size_t>(column)] = 1;
                    }
                }
            }
        }

        vertical = static_cast<uint16_t>(vertical - 1u);
        ++x_limit_index;
        // After the 24 ship rows, move from the ship's bottom to the
        // projected shadow plane exactly as carmask does.
        if (row + 1 == kFaithfulCarHeight) {
            const uint16_t difference =
                static_cast<uint16_t>(
                    input.shadow_height -
                    kFaithfulShadowZDifference);
            vertical =
                static_cast<uint16_t>(vertical - difference);
            x_limit_index +=
                static_cast<int>(static_cast<int16_t>(difference));
        }
    }
}

inline void write_page_pixel(
    FaithfulVideoResult& output, int offset, uint8_t value) {
    const uint16_t wrapped = static_cast<uint16_t>(offset);
    if (wrapped < output.pixels.size()) {
        output.pixels[wrapped] = value;
    }
}

inline uint8_t read_page_pixel(
    const FaithfulVideoResult& output, int offset) {
    const uint16_t wrapped = static_cast<uint16_t>(offset);
    if (wrapped < output.pixels.size()) {
        return output.pixels[wrapped];
    }
    return 0;
}

inline void paint_car_and_shadow(
    FaithfulVideoResult& output, const FaithfulVideoInput& input) {
    build_car_mask(output, input);
    output.shadow_offset = input.previous_shadow_offset;
    const int car_offset =
        (kFaithfulMaxZ - static_cast<int>(input.z)) *
            static_cast<int>(kFaithfulVideoWidth) +
        signed_word(input.x) - kFaithfulMinX;
    output.car_offset = static_cast<uint16_t>(car_offset);

    for (std::size_t column = 0;
         column < kFaithfulCarWidth; ++column) {
        for (std::size_t row = 0;
             row < kFaithfulCarHeight; ++row) {
            const std::size_t mask_index =
                row * kFaithfulCarWidth + column;
            const uint8_t pixel =
                input.car[
                    column * kFaithfulCarHeight + row];
            if (pixel != 0 &&
                output.car_mask[mask_index] != 0) {
                output.car_mask[mask_index] = 2;
                write_page_pixel(
                    output,
                    car_offset +
                        static_cast<int>(
                            row * kFaithfulVideoWidth + column),
                    pixel);
            }
        }
    }

    const uint16_t shape =
        static_cast<uint16_t>(
            input.shadow_height / kFaithfulShadowStep);
    if (shape >= kShadowRows.size()) return;

    const int shadow_offset =
        (kFaithfulMaxZ - static_cast<int>(input.z) +
         static_cast<int>(kFaithfulCarHeight) -
         kFaithfulShadowZDifference +
         static_cast<int>(input.shadow_height)) *
            static_cast<int>(kFaithfulVideoWidth) +
        signed_word(input.x) - kFaithfulMinX;
    output.shadow_offset = static_cast<uint16_t>(shadow_offset);
    for (std::size_t column = 0;
         column < kFaithfulCarWidth; ++column) {
        for (std::size_t row = 0;
             row < kFaithfulShadowHeight; ++row) {
            const std::size_t mask_index =
                (kFaithfulCarHeight + row) *
                    kFaithfulCarWidth +
                column;
            const bool silhouette =
                ((kShadowRows[shape][row] >> column) & 1u) != 0;
            if (!silhouette ||
                output.car_mask[mask_index] == 0) {
                continue;
            }
            output.car_mask[mask_index] = 2;
            const int offset =
                shadow_offset +
                static_cast<int>(
                    row * kFaithfulVideoWidth + column);
            uint8_t pixel = read_page_pixel(output, offset);
            if (pixel == 61) {
                // trek.asm:vgashd maps WALLROOFCOL (61) to
                // WALLRIGHTCOL (64).  This is a special wall-shadow shade,
                // not the ordinary left wall colour 63.
                pixel = 64;
            } else if (pixel != 0 && pixel < 16) {
                pixel = static_cast<uint8_t>(pixel + 45);
            }
            write_page_pixel(output, offset, pixel);
        }
    }
}

inline void paint_road_and_car(
    FaithfulVideoResult& output, const FaithfulVideoInput& input,
    const TrekPhase& phase) {
    std::ptrdiff_t road_offset =
        static_cast<std::ptrdiff_t>(input.y >> 3) *
            static_cast<std::ptrdiff_t>(
                kFaithfulRoadColumns * 2) +
        static_cast<std::ptrdiff_t>(
            (kFaithfulRoadRows - kFaithfulGroundRow) *
            kFaithfulRoadColumns * 2);
    std::size_t normal_trek_row = 0;
    std::size_t rows_remaining = kFaithfulRoadRows;
    std::size_t ground_half = 0;

    while (rows_remaining != 0) {
        std::size_t trek_row = normal_trek_row;
        if (rows_remaining == kFaithfulGroundRow) {
            trek_row =
                ground_half == 0
                    ? kFaithfulRoadRows
                    : kFaithfulRoadRows + 1;
        }

        for (unsigned side = 0; side != 2; ++side) {
            const bool right = side != 0;
            for (std::size_t column = 0;
                 column != kTrekHalfColumns; ++column) {
                road_element(
                    output, input, phase, trek_row,
                    column, right, road_offset);
                road_offset += 2;
                if (right) road_offset -= 4;
            }
            // The target executes this adjustment after *both* side walks.
            // After the left pass it moves lane 4 to lane 6 for the mirrored
            // pass; after the right pass it restores the row anchor before
            // the common row-stride subtraction below.
            road_offset +=
                static_cast<std::ptrdiff_t>(
                    (kFaithfulRoadColumns / 2 - 1) * 2);
        }

        if (rows_remaining == kFaithfulGroundRow) {
            ++ground_half;
            if (ground_half < 2) {
                road_offset -=
                    static_cast<std::ptrdiff_t>(
                        (kFaithfulRoadColumns / 2 + 1) * 2);
                output.ship_draw_order =
                    output.projected_primitives.size();
                paint_car_and_shadow(output, input);
                continue;
            }
        }

        ++normal_trek_row;
        road_offset -=
            static_cast<std::ptrdiff_t>(
                (2 * kFaithfulRoadColumns - 3) * 2);
        --rows_remaining;
    }
}

inline void validate_video_input(
    const FaithfulVideoInput& input) {
    if (input.background == nullptr ||
        input.background_size < kFaithfulVideoBytes) {
        throw std::invalid_argument(
            "faithful video background must contain 320x138 bytes");
    }
    if (input.road.data == nullptr && input.road.size != 0) {
        throw std::invalid_argument(
            "faithful video road pointer is null");
    }
    if (input.car == nullptr ||
        input.car_size < kFaithfulCarBytes) {
        throw std::invalid_argument(
            "faithful video car must contain 29x24 bytes");
    }
}

} // namespace faithful_video_detail

// The road's lowest scanline lands on VgaBuf's last line. Every release's
// TREKDAT gives line 32 (trek.asm LINE0). The 1992 Cosmonaut 2 beta's taller
// projection gives line 12, and its unpacked SKYROADS.EXE confirms it:
// `mov si,LINE0*320` / `add bp,LINE0*320` carry 3840, not 10240.
inline std::size_t faithful_video_line0(const TrekArchive& archive) {
    if (archive.lowest_span_row() >= kFaithfulVideoHeight) {
        throw std::out_of_range("TREKDAT projection is taller than VgaBuf");
    }
    return kFaithfulVideoHeight - 1u - archive.lowest_span_row();
}

// How many pixels higher the ship sits than in the releases. The beta raised
// its camera together with the ground: its game.c GROUND is 100*128 (0x3200)
// where every release has 80*128, while trek.asm's MAXZ stays 157, so the
// ship's screen row MAXZ-Z moves up by exactly the road's LINE0 shift.
// Gameplay keeps the release ground (heights are only used relative to it),
// so the faithful renderer applies the difference.
inline uint16_t faithful_ship_raise(const TrekArchive& archive) {
    return static_cast<uint16_t>(kFaithfulVideoLine0 - faithful_video_line0(archive));
}

inline FaithfulVideoResult render_faithful_video(
    const TrekArchive& archive, const FaithfulVideoInput& unraised) {
    faithful_video_detail::validate_video_input(unraised);
    FaithfulVideoInput input = unraised;
    input.z = static_cast<uint16_t>(input.z + faithful_ship_raise(archive));

    FaithfulVideoResult output;
    output.line0 = faithful_video_line0(archive);
    for (std::size_t index = 0;
         index < output.pixels.size(); ++index) {
        output.pixels[index] = input.background[index];
    }
    faithful_video_detail::paint_road_and_car(
        output, input,
        archive.phase(input.y & (kTrekPhaseCount - 1)));
    return output;
}

namespace faithful_vga_detail {

enum class CopyDirection : uint8_t {
    RestoreStaging,
    PresentVisible,
};

struct CopyCell {
    uint16_t colour = 0;
    uint16_t colour1 = 0;
    uint16_t height = 0;
    uint16_t front_colour = 0;
    uint16_t front_colour1 = 0;
    uint16_t front_height = 0;
    uint16_t side_colour = 0;
    uint16_t side_height = 0;
    uint16_t diagonal_height = 0;
    uint16_t columns = 0;
};

inline uint16_t structure_height(uint8_t selector) {
    constexpr std::array<uint8_t, 8> heights{{
        1, 2, 3, 3, 4, 4, 1, 1,
    }};
    return heights[selector & 7u];
}

inline uint8_t source_pixel(
    CopyDirection direction,
    const FaithfulVideoInput& input,
    const FaithfulVgaPresentationState& state,
    uint16_t offset) {
    if (static_cast<std::size_t>(offset) >=
        kFaithfulVideoBytes) {
        throw std::out_of_range(
            "faithful copydif source is outside VgaBuf");
    }
    if (direction == CopyDirection::PresentVisible) {
        return state.staging_pixels[offset];
    }
    if (input.background == nullptr ||
        input.background_size < kFaithfulVideoBytes) {
        throw std::invalid_argument(
            "faithful copydif background is incomplete");
    }
    return input.background[offset];
}

inline uint8_t& destination_pixel(
    CopyDirection direction,
    FaithfulVgaPresentationState& state,
    uint16_t offset) {
    if (static_cast<std::size_t>(offset) >=
        kFaithfulVideoBytes) {
        throw std::out_of_range(
            "faithful copydif destination is outside VgaBuf");
    }
    return direction == CopyDirection::PresentVisible
        ? state.visible_pixels[offset]
        : state.staging_pixels[offset];
}

inline void copy_word(
    CopyDirection direction,
    const FaithfulVideoInput& input,
    FaithfulVgaPresentationState& state,
    uint16_t offset) {
    destination_pixel(direction, state, offset) =
        source_pixel(direction, input, state, offset);
    const uint16_t next =
        static_cast<uint16_t>(offset + 1u);
    destination_pixel(direction, state, next) =
        source_pixel(direction, input, state, next);
}

inline const TrekShape& fragment_shape(
    const TrekPhase& phase,
    std::size_t row,
    std::size_t half_column,
    std::size_t role,
    std::size_t advance) {
    if (role >= kTrekIndexedElements.size()) {
        throw std::out_of_range(
            "faithful copydif shape role is out of range");
    }
    const std::size_t element =
        static_cast<std::size_t>(
            kTrekIndexedElements[role]) +
        advance;
    if (element >= kTrekElementCount) {
        throw std::out_of_range(
            "faithful copydif shape advance is out of range");
    }
    return phase.shape(
        row,
        half_column,
        static_cast<TrekElement>(element));
}

inline void copy_fragment(
    const TrekArchive& archive,
    const FaithfulVideoInput& input,
    FaithfulVgaPresentationState& state,
    CopyDirection direction,
    uint16_t coordinate,
    std::size_t row,
    std::size_t half_column,
    bool right,
    bool previous_row_shift) {
    const uint16_t selector =
        static_cast<uint16_t>(coordinate & 0x7FFFu);
    const std::size_t role =
        static_cast<std::size_t>(selector >> 8);
    const std::size_t advance =
        static_cast<std::size_t>(selector & 0x00FFu);
    const std::size_t previous_row =
        row + (previous_row_shift ? 1u : 0u);
    if (row >= kTrekVirtualRows ||
        previous_row >= kTrekVirtualRows) {
        throw std::out_of_range(
            "faithful copydif virtual row is out of range");
    }
    const TrekShape& previous = fragment_shape(
        archive.phase(
            state.last_road_phase &
            (kTrekPhaseCount - 1u)),
        previous_row,
        half_column,
        role,
        advance);
    const TrekShape& current = fragment_shape(
        archive.phase(
            input.y & (kTrekPhaseCount - 1u)),
        row,
        half_column,
        role,
        advance);

    std::size_t span_index = 0;
    uint32_t center = current.first_scanline_center;
    if ((coordinate & 0x8000u) == 0) {
        while (span_index < current.spans.size() &&
               center < previous.first_scanline_center) {
            ++span_index;
            center += kFaithfulVideoWidth;
        }
    }
    center +=
        static_cast<uint32_t>(
            faithful_video_line0(archive) * kFaithfulVideoWidth);
    for (; span_index < current.spans.size();
         ++span_index, center += kFaithfulVideoWidth) {
        const TrekSpan span = current.spans[span_index];
        uint16_t cursor = 0;
        uint16_t byte_count = span.length;
        if (!right) {
            cursor = static_cast<uint16_t>(
                center - span.outer_offset);
            const bool odd = (cursor & 1u) != 0;
            cursor = static_cast<uint16_t>(
                (cursor >> 1u) << 1u);
            if (odd) {
                byte_count =
                    static_cast<uint16_t>(
                        byte_count + 1u);
            }
        } else {
            cursor = static_cast<uint16_t>(
                center - 1u + span.outer_offset);
            const bool odd = (cursor & 1u) != 0;
            cursor = static_cast<uint16_t>(
                (cursor >> 1u) << 1u);
            if (odd) {
                byte_count =
                    static_cast<uint16_t>(
                        byte_count - 1u);
            }
            byte_count =
                static_cast<uint16_t>(
                    byte_count + 1u);
        }
        const uint16_t words =
            static_cast<uint16_t>(
                (byte_count >> 1u) +
                (byte_count & 1u));
        for (uint16_t word = 0;
             word < words; ++word) {
            copy_word(
                direction,
                input,
                state,
                cursor);
            cursor = static_cast<uint16_t>(
                right ? cursor - 2u : cursor + 2u);
        }
    }
}

template <typename CopyFragment>
inline void find_fragments_restore(
    const CopyCell& cell,
    CopyFragment&& copy) {
    if (cell.colour == 0 &&
        cell.front_colour != 0) {
        if (cell.front_height == 1) copy(0x0000u);
        if (cell.side_colour == 0) copy(0x0001u);
    }
    if (cell.height < 3) {
        if (cell.front_height == 3) copy(0x0200u);
        if (cell.front_height >= 3 &&
            cell.side_height < 3) {
            copy(0x0201u);
        }
    }
    if (cell.height == 1 &&
        cell.front_height == 2) {
        for (uint16_t fragment = 0;
             fragment < 6u; ++fragment) {
            copy(static_cast<uint16_t>(
                0x0400u + fragment));
        }
    }
    if (cell.height < 4 &&
        cell.front_height == 4) {
        copy(0x0500u);
        if (cell.side_height < 4) copy(0x0501u);
    }
}

template <typename CopyFragment>
inline void find_fragments_present(
    const CopyCell& cell,
    CopyFragment&& copy) {
    if (cell.height == 1 &&
        cell.front_colour != cell.colour &&
        cell.front_height == 1) {
        copy(0x0000u);
    }
    if (cell.colour != 0 &&
        cell.front_colour == 0 &&
        (cell.columns <= 2 ||
         cell.diagonal_height == 1)) {
        copy(0x8002u);
    }
    if (cell.side_colour == 0 &&
        cell.front_colour != cell.colour &&
        cell.diagonal_height == 1) {
        copy(0x0001u);
    }
    if ((cell.height == 2 || cell.height == 3) &&
        (cell.front_height != cell.height ||
         cell.front_colour1 != cell.colour1)) {
        copy(0x0200u);
    }
    if (cell.height >= 2 &&
        cell.front_height < 3 &&
        !(cell.height == 2 &&
          cell.front_height == 2)) {
        copy(0x8300u);
    }
    if ((cell.height == 2 &&
         cell.front_height != 2) ||
        (cell.height >= 3 &&
         cell.front_height < 3 &&
         cell.side_height < 3)) {
        copy(0x0201u);
    }
    if (cell.height == 4 &&
        (cell.front_height != cell.height ||
         cell.front_colour1 != cell.colour1)) {
        copy(0x0500u);
    }
    if (cell.height == 4 &&
        cell.front_height < 4) {
        copy(0x8502u);
        if (cell.side_height < 4) copy(0x0501u);
    }
    if (cell.front_height <= cell.height) return;

    if (cell.height <= 2) {
        if (cell.front_height == 4) {
            copy(0x0500u);
            if (cell.side_height != 4 &&
                cell.diagonal_height != 4) {
                copy(0x0501u);
            }
            if (cell.side_height < 3 &&
                cell.diagonal_height < 3) {
                copy(0x0201u);
            }
        } else if (cell.front_height == 2) {
            for (uint16_t fragment = 0;
                 fragment < 6u; ++fragment) {
                copy(static_cast<uint16_t>(
                    0x0400u + fragment));
            }
        } else {
            copy(0x0200u);
            if (cell.side_height < 3 &&
                cell.diagonal_height < 3) {
                copy(0x0201u);
            }
        }
    } else {
        copy(0x0500u);
        if (cell.side_height != 4 &&
            cell.diagonal_height != 4) {
            copy(0x0501u);
        }
    }
}

inline void copy_sprite(
    CopyDirection direction,
    const FaithfulVideoInput& input,
    FaithfulVgaPresentationState& state,
    uint16_t base,
    const std::array<uint8_t, kFaithfulMaskBytes>& mask,
    std::size_t mask_row,
    std::size_t row_count) {
    for (std::size_t row = 0;
         row < row_count; ++row) {
        for (std::size_t column = 0;
             column < kFaithfulCarWidth; ++column) {
            const std::size_t mask_index =
                (mask_row + row) *
                    kFaithfulCarWidth +
                column;
            if (mask[mask_index] != 2u) continue;
            const uint16_t offset =
                static_cast<uint16_t>(
                    base +
                    row * kFaithfulVideoWidth +
                    column);
            destination_pixel(direction, state, offset) =
                source_pixel(
                    direction,
                    input,
                    state,
                    offset);
        }
    }
}

inline void copy_car_regions(
    CopyDirection direction,
    const FaithfulVideoInput& input,
    FaithfulVgaPresentationState& state,
    const FaithfulVideoResult* current) {
    copy_sprite(
        direction,
        input,
        state,
        state.last_car_offset,
        state.last_car_mask,
        0,
        kFaithfulCarHeight);
    copy_sprite(
        direction,
        input,
        state,
        state.last_shadow_offset,
        state.last_car_mask,
        kFaithfulCarHeight,
        kFaithfulShadowHeight);
    if (direction != CopyDirection::PresentVisible ||
        current == nullptr) {
        return;
    }
    copy_sprite(
        direction,
        input,
        state,
        current->car_offset,
        current->car_mask,
        0,
        kFaithfulCarHeight);
    copy_sprite(
        direction,
        input,
        state,
        current->shadow_offset,
        current->car_mask,
        kFaithfulCarHeight,
        kFaithfulShadowHeight);
}

inline void copy_all(
    const TrekArchive& archive,
    CopyDirection direction,
    const FaithfulVideoInput& input,
    FaithfulVgaPresentationState& state) {
    const std::size_t begin =
        input.all_screen
        ? 0u
        : faithful_video_line0(archive) *
              kFaithfulVideoWidth;
    for (std::size_t offset = begin;
         offset < kFaithfulVideoBytes;
         ++offset) {
        destination_pixel(
            direction,
            state,
            static_cast<uint16_t>(offset)) =
            source_pixel(
                direction,
                input,
                state,
                static_cast<uint16_t>(offset));
    }
}

inline CopyCell copy_cell(
    const FaithfulVideoInput& input,
    std::ptrdiff_t road_offset,
    bool right,
    uint16_t columns) {
    const auto byte =
        [&](std::ptrdiff_t relative) {
            return input.road.read(
                road_offset + relative);
        };
    const std::ptrdiff_t side =
        right ? -2 : 2;
    const uint8_t current = byte(0);
    const uint8_t front =
        byte(-static_cast<std::ptrdiff_t>(
            kFaithfulRoadColumns * 2));
    const uint8_t beside = byte(side);
    return {
        static_cast<uint16_t>(current & 0x0Fu),
        static_cast<uint16_t>(current >> 4),
        structure_height(byte(1)),
        static_cast<uint16_t>(front & 0x0Fu),
        static_cast<uint16_t>(front >> 4),
        structure_height(byte(
            1 -
            static_cast<std::ptrdiff_t>(
                kFaithfulRoadColumns * 2))),
        static_cast<uint16_t>(beside & 0x0Fu),
        structure_height(byte(side + 1)),
        structure_height(byte(
            side + 1 -
            static_cast<std::ptrdiff_t>(
                kFaithfulRoadColumns * 2))),
        columns,
    };
}

inline void copy_differences(
    const TrekArchive& archive,
    const FaithfulVideoInput& input,
    FaithfulVgaPresentationState& state,
    CopyDirection direction,
    const FaithfulVideoResult* current) {
    const uint16_t difference =
        static_cast<uint16_t>(
            input.y - state.last_road_phase);
    if (input.all_screen ||
        difference >= kTrekPhaseCount) {
        copy_all(archive, direction, input, state);
    } else if (difference != 0) {
        const bool previous_row_shift =
            (input.y >> 3u) ==
            (state.last_road_phase >> 3u);
        std::ptrdiff_t row_offset =
            static_cast<std::ptrdiff_t>(
                input.y >> 3u) *
                static_cast<std::ptrdiff_t>(
                    kFaithfulRoadColumns * 2) +
            static_cast<std::ptrdiff_t>(
                (kFaithfulRoadRows -
                 kFaithfulGroundRow) *
                kFaithfulRoadColumns * 2);
        // copydif processes Rows=11..2; row 1 is the sentinel exit.
        for (uint16_t rows = kFaithfulRoadRows;
             rows > 1u; --rows) {
            const std::size_t trek_row =
                kFaithfulRoadRows - rows;
            for (uint16_t columns = 1;
                 columns <= kTrekHalfColumns;
                 ++columns) {
                for (unsigned side = 0;
                     side != 2u; ++side) {
                    const bool right = side != 0;
                    const std::ptrdiff_t lane =
                        !right
                        ? static_cast<std::ptrdiff_t>(
                              kTrekHalfColumns -
                              columns)
                        : static_cast<std::ptrdiff_t>(
                              kTrekHalfColumns -
                              columns +
                              (columns - 1u) * 2u);
                    const std::ptrdiff_t road =
                        row_offset + lane * 2;
                    const CopyCell cell =
                        copy_cell(
                            input,
                            road,
                            right,
                            columns);
                    const std::size_t half_column =
                        kTrekHalfColumns - columns;
                    const auto fragment =
                        [&](uint16_t coordinate) {
                            copy_fragment(
                                archive,
                                input,
                                state,
                                direction,
                                coordinate,
                                trek_row,
                                half_column,
                                right,
                                previous_row_shift);
                        };
                    if (direction ==
                        CopyDirection::RestoreStaging) {
                        find_fragments_restore(
                            cell, fragment);
                    } else {
                        find_fragments_present(
                            cell, fragment);
                    }
                }
            }
            row_offset -=
                static_cast<std::ptrdiff_t>(
                    kFaithfulRoadColumns * 2);
        }
    }
    copy_car_regions(
        direction, input, state, current);
}

} // namespace faithful_vga_detail

inline FaithfulVideoResult render_faithful_video_presented(
    const TrekArchive& archive,
    const FaithfulVideoInput& input,
    FaithfulVgaPresentationState& state) {
    faithful_video_detail::validate_video_input(input);
    if (state.initialized) {
        const auto invalid_mask = [](uint8_t value) {
            return value > 2u;
        };
        if (state.current_car_mask_tail > 2u ||
            std::any_of(
                state.last_car_mask.begin(),
                state.last_car_mask.end(),
                invalid_mask)) {
            throw std::invalid_argument(
                "faithful imported car mask is outside domain 0..2");
        }
    }
    if (!state.initialized) {
        const std::size_t bytes = std::min(
            input.background_size,
            state.staging_pixels.size());
        std::copy_n(
            input.background,
            bytes,
            state.staging_pixels.begin());
        std::copy_n(
            input.background,
            bytes,
            state.visible_pixels.begin());
        state.last_road_phase = input.y;
        state.initialized = true;
    }

    faithful_vga_detail::copy_differences(
        archive,
        input,
        state,
        faithful_vga_detail::CopyDirection::RestoreStaging,
        nullptr);

    FaithfulVideoInput staged_input = input;
    staged_input.background =
        state.staging_pixels.data();
    staged_input.background_size =
        kFaithfulVideoBytes;
    staged_input.car_mask_tail =
        state.current_car_mask_tail;
    staged_input.previous_shadow_offset =
        state.last_shadow_offset;
    FaithfulVideoResult result =
        render_faithful_video(
            archive, staged_input);
    std::copy(
        result.pixels.begin(),
        result.pixels.end(),
        state.staging_pixels.begin());

    faithful_vga_detail::copy_differences(
        archive,
        input,
        state,
        faithful_vga_detail::CopyDirection::PresentVisible,
        &result);
    std::copy_n(
        state.visible_pixels.begin(),
        result.pixels.size(),
        result.pixels.begin());

    state.last_road_phase = input.y;
    state.last_car_offset = result.car_offset;
    state.last_shadow_offset = result.shadow_offset;
    state.current_car_mask_tail =
        result.car_mask.back();
    // trek.asm copies 478 words and deliberately preserves LastCarMask[956].
    std::copy_n(
        result.car_mask.begin(),
        kFaithfulMaskBytes - 1u,
        state.last_car_mask.begin());
    return result;
}

} // namespace skyroads
