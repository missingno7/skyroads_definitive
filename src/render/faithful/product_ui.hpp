// Indexed 320x200 product UI composition and a tiny authored overlay font.
#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "gameplay_visual_assets.hpp"
#include "picture_archive.hpp"

namespace skyroads {

struct ProductUiSurface {
    IndexedFrame pixels{};
    GameplayPalette palette{};
};

inline void product_ui_install_palette(
    ProductUiSurface& surface,
    const PictureArchive& archive,
    std::size_t base) {
    if (base > surface.palette.size() ||
        archive.palette.size() >
            surface.palette.size() - base) {
        throw std::out_of_range(
            "product UI palette band exceeds 256 entries");
    }
    for (std::size_t index = 0;
         index < archive.palette.size(); ++index) {
        surface.palette[base + index] =
            archive.palette[index];
    }
}

inline void product_ui_draw_picture(
    ProductUiSurface& surface,
    const IndexedPicture& picture,
    uint8_t palette_base,
    bool transparent_zero = true) {
    const std::size_t rows = picture.lines;
    const std::size_t columns = picture.line_length;
    if (columns != 0 &&
        rows > picture.pixels.max_size() / columns) {
        throw std::out_of_range(
            "product UI picture dimensions overflow");
    }
    if (picture.pixels.size() != rows * columns) {
        throw std::invalid_argument(
            "product UI picture pixel count differs from dimensions");
    }
    for (std::size_t row = 0; row < picture.lines; ++row) {
        // draw_picture advances the VGA destination by the fixed mode-13h
        // pitch, while advancing the packed source by p->len.  Using the
        // picture width for both strides shears every narrow menu sprite.
        const std::size_t destination =
            static_cast<std::size_t>(
                picture.destination_offset) +
            row * 320u;
        if (destination > surface.pixels.size() ||
            picture.line_length >
                surface.pixels.size() - destination) {
            throw std::out_of_range(
                "product UI picture exceeds 320x200");
        }
        const std::size_t source = row * picture.line_length;
        for (std::size_t column = 0;
             column < picture.line_length; ++column) {
            const uint8_t local =
                picture.pixels[source + column];
            if (transparent_zero && local == 0) continue;
            const unsigned rebased =
                local == 0
                ? 0u
                : static_cast<unsigned>(palette_base) + local;
            if (rebased > 255u) {
                throw std::out_of_range(
                    "product UI palette index overflows");
            }
            surface.pixels[destination + column] =
                static_cast<uint8_t>(rebased);
        }
    }
}

inline void product_ui_draw_picture_at(
    ProductUiSurface& surface,
    const IndexedPicture& picture,
    uint32_t destination_offset,
    uint8_t palette_base,
    bool transparent_zero = true) {
    IndexedPicture positioned = picture;
    positioned.destination_offset = destination_offset;
    product_ui_draw_picture(
        surface, positioned, palette_base, transparent_zero);
}

inline void product_ui_draw_archive(
    ProductUiSurface& surface,
    const PictureArchive& archive,
    uint8_t palette_base,
    bool transparent_zero = true,
    std::size_t picture_index = 0) {
    if (picture_index >= archive.pictures.size()) {
        throw std::out_of_range(
            "product UI picture index is out of range");
    }
    product_ui_install_palette(
        surface, archive, palette_base);
    product_ui_draw_picture(
        surface, archive.pictures[picture_index],
        palette_base, transparent_zero);
}

// GOMENU.LZS of the 1992 Cosmonaut 2 beta holds a backdrop, ten 160x39
// episode tiles (name and picture, each carrying its own screen position in
// the 2x5 grid) and the completion marker. Its gomenu() loads the backdrop's
// palette at colour 200 and the tiles' at colour 0, then pastes the tiles
// over the backdrop. Every release ships that composition as one picture
// followed by the marker, so a tiled set is composed into that layout here
// and the rest of the product never sees the difference. Other layouts are
// returned unchanged.
inline std::vector<PictureArchive> compose_level_select(
    std::vector<PictureArchive> archives) {
    constexpr std::size_t kEpisodeTiles = 10;
    constexpr uint8_t kBackdropBase = 200;
    if (archives.size() != 3 || archives[0].pictures.size() != 1 ||
        archives[1].pictures.size() != kEpisodeTiles) {
        return archives;
    }
    ProductUiSurface surface;
    product_ui_draw_archive(surface, archives[0], kBackdropBase, false);
    product_ui_install_palette(surface, archives[1], 0);
    for (const IndexedPicture& tile : archives[1].pictures) {
        product_ui_draw_picture(surface, tile, 0, true);
    }
    PictureArchive composed;
    composed.palette.assign(
        surface.palette.begin(),
        surface.palette.begin() + kBackdropBase + archives[0].palette.size());
    IndexedPicture picture;
    picture.lines = 200;
    picture.line_length = 320;
    picture.pixels.assign(surface.pixels.begin(), surface.pixels.end());
    composed.pictures.push_back(std::move(picture));
    std::vector<PictureArchive> out;
    out.push_back(std::move(composed));
    out.push_back(std::move(archives[2]));
    return out;
}

inline void product_ui_rect(
    ProductUiSurface& surface,
    int x, int y, int width, int height,
    uint8_t color) {
    if (width < 0 || height < 0) {
        throw std::invalid_argument(
            "product UI rectangle has a negative size");
    }
    for (int row = 0; row < height; ++row) {
        for (int column = 0; column < width; ++column) {
            const int px = x + column;
            const int py = y + row;
            if (px >= 0 && px < static_cast<int>(kFaithfulWidth) &&
                py >= 0 && py < static_cast<int>(kFaithfulHeight)) {
                surface.pixels[
                    static_cast<std::size_t>(py) * kFaithfulWidth +
                    static_cast<std::size_t>(px)] = color;
            }
        }
    }
}

} // namespace skyroads
