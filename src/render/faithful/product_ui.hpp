// Indexed 320x200 product UI composition and a tiny authored overlay font.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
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

namespace product_ui_detail {

inline constexpr std::array<uint8_t, 7> glyph(char value) {
    switch (value) {
    case 'A': return {{14,17,17,31,17,17,17}};
    case 'B': return {{30,17,17,30,17,17,30}};
    case 'C': return {{14,17,16,16,16,17,14}};
    case 'D': return {{30,17,17,17,17,17,30}};
    case 'E': return {{31,16,16,30,16,16,31}};
    case 'F': return {{31,16,16,30,16,16,16}};
    case 'G': return {{14,17,16,23,17,17,15}};
    case 'H': return {{17,17,17,31,17,17,17}};
    case 'I': return {{14,4,4,4,4,4,14}};
    case 'J': return {{7,2,2,2,18,18,12}};
    case 'K': return {{17,18,20,24,20,18,17}};
    case 'L': return {{16,16,16,16,16,16,31}};
    case 'M': return {{17,27,21,21,17,17,17}};
    case 'N': return {{17,25,21,19,17,17,17}};
    case 'O': return {{14,17,17,17,17,17,14}};
    case 'P': return {{30,17,17,30,16,16,16}};
    case 'Q': return {{14,17,17,17,21,18,13}};
    case 'R': return {{30,17,17,30,20,18,17}};
    case 'S': return {{15,16,16,14,1,1,30}};
    case 'T': return {{31,4,4,4,4,4,4}};
    case 'U': return {{17,17,17,17,17,17,14}};
    case 'V': return {{17,17,17,17,17,10,4}};
    case 'W': return {{17,17,17,21,21,21,10}};
    case 'X': return {{17,17,10,4,10,17,17}};
    case 'Y': return {{17,17,10,4,4,4,4}};
    case 'Z': return {{31,1,2,4,8,16,31}};
    case '0': return {{14,17,19,21,25,17,14}};
    case '1': return {{4,12,4,4,4,4,14}};
    case '2': return {{14,17,1,2,4,8,31}};
    case '3': return {{30,1,1,14,1,1,30}};
    case '4': return {{2,6,10,18,31,2,2}};
    case '5': return {{31,16,16,30,1,1,30}};
    case '6': return {{14,16,16,30,17,17,14}};
    case '7': return {{31,1,2,4,8,8,8}};
    case '8': return {{14,17,17,14,17,17,14}};
    case '9': return {{14,17,17,15,1,1,14}};
    case '-': return {{0,0,0,31,0,0,0}};
    case ':': return {{0,4,4,0,4,4,0}};
    case '.': return {{0,0,0,0,0,6,6}};
    case '/': return {{1,2,2,4,8,8,16}};
    case '<': return {{2,4,8,16,8,4,2}};
    case '>': return {{8,4,2,1,2,4,8}};
    case '[': return {{14,8,8,8,8,8,14}};
    case ']': return {{14,2,2,2,2,2,14}};
    default: return {{0,0,0,0,0,0,0}};
    }
}

} // namespace product_ui_detail

inline void product_ui_text(
    ProductUiSurface& surface,
    int x, int y,
    const std::string& text,
    uint8_t color,
    int scale = 1) {
    if (scale <= 0) {
        throw std::invalid_argument(
            "product UI text scale must be positive");
    }
    int cursor = x;
    for (char raw : text) {
        const char value =
            raw >= 'a' && raw <= 'z'
            ? static_cast<char>(raw - 'a' + 'A')
            : raw;
        const auto rows =
            product_ui_detail::glyph(value);
        for (int row = 0; row < 7; ++row) {
            for (int column = 0; column < 5; ++column) {
                if ((rows[static_cast<std::size_t>(row)] &
                     (1u << (4 - column))) == 0) {
                    continue;
                }
                for (int sy = 0; sy < scale; ++sy) {
                    for (int sx = 0; sx < scale; ++sx) {
                        const int px = cursor + column * scale + sx;
                        const int py = y + row * scale + sy;
                        if (px >= 0 &&
                            px < static_cast<int>(kFaithfulWidth) &&
                            py >= 0 &&
                            py < static_cast<int>(kFaithfulHeight)) {
                            surface.pixels[
                                static_cast<std::size_t>(py) *
                                    kFaithfulWidth +
                                static_cast<std::size_t>(px)] =
                                color;
                        }
                    }
                }
            }
        }
        cursor += 6 * scale;
    }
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

struct ProductUiOverlayColors {
    uint8_t background = 0;
    uint8_t accent = 0;
    uint8_t foreground = 0;
};

inline uint8_t product_ui_nearest_palette_color(
    const GameplayPalette& palette,
    PicturePaletteColor target) {
    std::size_t nearest = 0;
    unsigned nearest_distance = ~0u;
    for (std::size_t index = 0; index < palette.size(); ++index) {
        const int red = static_cast<int>(palette[index].red) - target.red;
        const int green =
            static_cast<int>(palette[index].green) - target.green;
        const int blue = static_cast<int>(palette[index].blue) - target.blue;
        const unsigned distance = static_cast<unsigned>(
            red * red + green * green + blue * blue);
        if (distance < nearest_distance) {
            nearest = index;
            nearest_distance = distance;
        }
    }
    return static_cast<uint8_t>(nearest);
}

inline ProductUiOverlayColors product_ui_overlay_colors(
    const ProductUiSurface& surface) {
    // Never reserve or rewrite game palette entries for product chrome.
    // Gameplay backgrounds legitimately use the high indices, including
    // 252..255. Reusing their nearest current colours also makes overlays
    // naturally follow the game's palette fades.
    return {
        product_ui_nearest_palette_color(surface.palette, {4, 5, 9}),
        product_ui_nearest_palette_color(surface.palette, {63, 48, 8}),
        product_ui_nearest_palette_color(surface.palette, {63, 63, 63}),
    };
}

} // namespace skyroads
