// Product-owned indexed visual assets for the faithful 320x200 presentation.
//
// This layer turns decoded CMAP/PICT and HUD archives into semantic product
// objects.  It owns palette-band installation, the target-proven nonzero
// index rebasing rule, background/dashboard composition, ship-frame slicing,
// and HUD mask painting.  It has no filesystem, PortForge, guest-memory,
// generated-code, or platform dependency.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "hud_segment_archive.hpp"
#include "picture_archive.hpp"
#include "roads_archive.hpp"

namespace skyroads {

inline constexpr std::size_t kFaithfulWidth = 320;
inline constexpr std::size_t kFaithfulHeight = 200;
inline constexpr std::size_t kFaithfulPixels =
    kFaithfulWidth * kFaithfulHeight;
inline constexpr std::size_t kGameplayWorldCount = 10;
inline constexpr std::size_t kShipFrameWidth = 24;
inline constexpr std::size_t kShipFrameHeight = 30;
inline constexpr std::size_t kShipFramePixels =
    kShipFrameWidth * kShipFrameHeight;
// 325B reads CARS in column-major order: the visible rocket is 29 columns
// by 24 rows inside each wider 24x30 storage stride.
inline constexpr std::size_t kShipRasterWidth = 29;
inline constexpr std::size_t kShipRasterHeight = 24;
inline constexpr std::size_t kShipRasterPixels =
    kShipRasterWidth * kShipRasterHeight;
inline constexpr std::size_t kShipFrameCount = 77;
inline constexpr uint8_t kCarPaletteBase = 72;
inline constexpr uint8_t kDashboardPaletteBase = 92;
inline constexpr uint8_t kBackgroundPaletteBase = 142;

using IndexedFrame = std::array<uint8_t, kFaithfulPixels>;
using GameplayPalette =
    std::array<PicturePaletteColor, 256>;

struct IndexedShipFrame {
    std::array<uint8_t, kShipFramePixels> pixels{};
};

class GameplayVisualAssetError : public std::runtime_error {
public:
    explicit GameplayVisualAssetError(const std::string& message)
        : std::runtime_error(message) {}
};

namespace gameplay_visual_detail {

inline uint8_t rebase(uint8_t local, uint8_t base) {
    if (local == 0) return 0;
    const unsigned value =
        static_cast<unsigned>(local) + base;
    if (value > 255u) {
        throw GameplayVisualAssetError(
            "indexed-picture palette rebasing overflows");
    }
    return static_cast<uint8_t>(value);
}

inline void validate_picture(
    const IndexedPicture& picture,
    uint16_t destination, uint16_t lines,
    uint16_t line_length, const char* label) {
    if (picture.destination_offset != destination ||
        picture.lines != lines ||
        picture.line_length != line_length ||
        picture.pixels.size() !=
            static_cast<std::size_t>(lines) * line_length) {
        throw GameplayVisualAssetError(
            std::string(label) + " geometry differs");
    }
}

inline void validate_palette_count(
    const PictureArchive& archive, std::size_t expected,
    const char* label) {
    if (archive.palette.size() != expected ||
        archive.ega_colors.size() != expected) {
        throw GameplayVisualAssetError(
            std::string(label) + " palette size differs");
    }
}

inline void install_palette(
    GameplayPalette& destination,
    const std::vector<PicturePaletteColor>& source,
    std::size_t base, const char* label) {
    if (base > destination.size() ||
        source.size() > destination.size() - base) {
        throw GameplayVisualAssetError(
            std::string(label) + " palette band exceeds 256 colors");
    }
    for (std::size_t index = 0; index < source.size(); ++index) {
        destination[base + index] = source[index];
    }
}

inline void draw_picture(
    IndexedFrame& frame, const IndexedPicture& picture,
    uint8_t palette_base, bool transparent_zero) {
    for (std::size_t row = 0; row < picture.lines; ++row) {
        const std::size_t row_destination =
            static_cast<std::size_t>(picture.destination_offset) +
            row * picture.line_length;
        if (row_destination > frame.size() ||
            picture.line_length >
                frame.size() - row_destination) {
            throw GameplayVisualAssetError(
                "indexed picture exceeds the faithful framebuffer");
        }
        const std::size_t source = row * picture.line_length;
        for (std::size_t column = 0;
             column < picture.line_length; ++column) {
            const uint8_t local = picture.pixels[source + column];
            if (transparent_zero && local == 0) continue;
            frame[row_destination + column] =
                rebase(local, palette_base);
        }
    }
}

} // namespace gameplay_visual_detail

class GameplayVisualAssets {
public:
    static GameplayVisualAssets create(
        PictureArchive cars,
        PictureArchive dashboard,
        std::array<PictureArchive, kGameplayWorldCount> worlds,
        HudSegmentArchive speed,
        HudSegmentArchive oxygen,
        HudSegmentArchive fuel) {
        gameplay_visual_detail::validate_palette_count(
            cars, 20, "CARS");
        if (cars.pictures.size() != 1) {
            throw GameplayVisualAssetError(
                "CARS picture count differs");
        }
        gameplay_visual_detail::validate_picture(
            cars.pictures.front(), 0, 2310, 24, "CARS");

        gameplay_visual_detail::validate_palette_count(
            dashboard, 50, "DASHBRD");
        if (dashboard.pictures.size() != 2) {
            throw GameplayVisualAssetError(
                "DASHBRD picture count differs");
        }
        gameplay_visual_detail::validate_picture(
            dashboard.pictures[0],
            static_cast<uint16_t>(129u * kFaithfulWidth),
            71, 320, "DASHBRD VGA");

        for (std::size_t index = 0; index < worlds.size(); ++index) {
            gameplay_visual_detail::validate_palette_count(
                worlds[index], 114, "WORLD");
            if (worlds[index].pictures.size() != 1) {
                throw GameplayVisualAssetError(
                    "WORLD" + std::to_string(index) +
                    " picture count differs");
            }
            gameplay_visual_detail::validate_picture(
                worlds[index].pictures.front(), 0, 138, 320,
                "WORLD");
        }
        if (speed.segments.size() != 34 ||
            oxygen.segments.size() != 10 ||
            fuel.segments.size() != 10) {
            throw GameplayVisualAssetError(
                "HUD archive division counts differ");
        }

        return GameplayVisualAssets(
            std::move(cars), std::move(dashboard),
            std::move(worlds), std::move(speed),
            std::move(oxygen), std::move(fuel));
    }

    GameplayPalette palette(
        const LevelPalette& road, std::size_t world) const {
        if (world >= worlds_.size()) {
            throw std::out_of_range(
                "gameplay world index is out of range");
        }
        GameplayPalette result{};
        for (std::size_t index = 0; index < road.size(); ++index) {
            result[index] = {
                road[index].red,
                road[index].green,
                road[index].blue,
            };
        }
        gameplay_visual_detail::install_palette(
            result, cars_.palette, kCarPaletteBase, "CARS");
        gameplay_visual_detail::install_palette(
            result, dashboard_.palette,
            kDashboardPaletteBase, "DASHBRD");
        gameplay_visual_detail::install_palette(
            result, worlds_[world].palette,
            kBackgroundPaletteBase, "WORLD");
        return result;
    }

    IndexedFrame base_frame(std::size_t world) const {
        IndexedFrame result = world_frame(world);
        // The dashboard begins at row 129 and uses zero as transparency,
        // retaining nine rows of the world behind its shaped upper edge.
        gameplay_visual_detail::draw_picture(
            result, dashboard_.pictures.front(),
            kDashboardPaletteBase, true);
        return result;
    }

    IndexedFrame world_frame(std::size_t world) const {
        if (world >= worlds_.size()) {
            throw std::out_of_range(
                "gameplay world index is out of range");
        }
        IndexedFrame result{};
        // A world raster is stored as the first 138 rows.  Index zero is an
        // ordinary road-palette color here, so the copy is opaque.
        gameplay_visual_detail::draw_picture(
            result, worlds_[world].pictures.front(),
            kBackgroundPaletteBase, false);
        return result;
    }

    IndexedShipFrame ship_frame(std::size_t index) const {
        if (index >= kShipFrameCount) {
            throw std::out_of_range(
                "ship frame index is out of range");
        }
        IndexedShipFrame result;
        const IndexedPicture& sheet = cars_.pictures.front();
        const std::size_t begin = index * kShipFramePixels;
        for (std::size_t pixel = 0;
             pixel < result.pixels.size(); ++pixel) {
            result.pixels[pixel] =
                gameplay_visual_detail::rebase(
                    sheet.pixels[begin + pixel],
                    kCarPaletteBase);
        }
        return result;
    }

    std::array<uint8_t, kShipRasterPixels> ship_raster(
        std::size_t index) const {
        const IndexedShipFrame frame = ship_frame(index);
        std::array<uint8_t, kShipRasterPixels> result{};
        for (std::size_t column = 0;
             column < kShipRasterWidth; ++column) {
            for (std::size_t row = 0;
                 row < kShipRasterHeight; ++row) {
                result[row * kShipRasterWidth + column] =
                    frame.pixels[
                        column * kShipRasterHeight + row];
            }
        }
        return result;
    }

    void paint_speed(
        IndexedFrame& frame, std::size_t division, bool on) const {
        paint_hud(frame, speed_, division, on);
    }

    void paint_oxygen(
        IndexedFrame& frame, std::size_t division, bool on) const {
        paint_hud(frame, oxygen_, division, on);
    }

    void paint_fuel(
        IndexedFrame& frame, std::size_t division, bool on) const {
        paint_hud(frame, fuel_, division, on);
    }

    const PictureArchive& cars() const { return cars_; }
    const PictureArchive& dashboard() const { return dashboard_; }
    const PictureArchive& world(std::size_t index) const {
        if (index >= worlds_.size()) {
            throw std::out_of_range(
                "gameplay world index is out of range");
        }
        return worlds_[index];
    }
    // The same art with one world's picture and palette replaced: a map's
    // own background, or a world taken from another installed game.
    GameplayVisualAssets with_world(std::size_t index, PictureArchive picture) const {
        if (index >= worlds_.size()) {
            throw std::out_of_range("gameplay world index is out of range");
        }
        gameplay_visual_detail::validate_palette_count(picture, 114, "WORLD");
        if (picture.pictures.size() != 1) {
            throw GameplayVisualAssetError("WORLD picture count differs");
        }
        gameplay_visual_detail::validate_picture(picture.pictures.front(), 0, 138, 320, "WORLD");
        GameplayVisualAssets copy = *this;
        copy.worlds_[index] = std::move(picture);
        return copy;
    }
    const HudSegmentArchive& speed() const { return speed_; }
    const HudSegmentArchive& oxygen() const { return oxygen_; }
    const HudSegmentArchive& fuel() const { return fuel_; }

private:
    GameplayVisualAssets(
        PictureArchive cars,
        PictureArchive dashboard,
        std::array<PictureArchive, kGameplayWorldCount> worlds,
        HudSegmentArchive speed,
        HudSegmentArchive oxygen,
        HudSegmentArchive fuel)
        : cars_(std::move(cars)),
          dashboard_(std::move(dashboard)),
          worlds_(std::move(worlds)),
          speed_(std::move(speed)),
          oxygen_(std::move(oxygen)),
          fuel_(std::move(fuel)) {}

    static void paint_hud(
        IndexedFrame& frame, const HudSegmentArchive& archive,
        std::size_t division, bool on) {
        if (division >= archive.segments.size()) {
            throw std::out_of_range(
                "HUD division index is out of range");
        }
        const HudSegment& segment = archive.segments[division];
        for (std::size_t row = 0; row < segment.height; ++row) {
            const std::size_t destination =
                static_cast<std::size_t>(
                    segment.destination_offset) +
                row * kFaithfulWidth;
            if (destination > frame.size() ||
                segment.width > frame.size() - destination) {
                throw GameplayVisualAssetError(
                    "HUD segment exceeds the faithful framebuffer");
            }
            const std::size_t source = row * segment.width;
            for (std::size_t column = 0;
                 column < segment.width; ++column) {
                const uint8_t mask =
                    segment.mask[source + column];
                if (mask == 0) continue;
                const uint8_t local =
                    mask == 1
                    ? static_cast<uint8_t>(on ? 2 : 0)
                    : static_cast<uint8_t>(on ? 3 : 1);
                frame[destination + column] =
                    static_cast<uint8_t>(
                        kDashboardPaletteBase + local);
            }
        }
    }

    PictureArchive cars_;
    PictureArchive dashboard_;
    std::array<PictureArchive, kGameplayWorldCount> worlds_;
    HudSegmentArchive speed_;
    HudSegmentArchive oxygen_;
    HudSegmentArchive fuel_;
};

} // namespace skyroads
