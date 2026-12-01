// Exact VGA completion-message raster used by the original game parent.
//
// In mode 13h ega_init() is a no-op. text() advances eight pixels per byte
// and miscasm.asm:putv_char writes only set bits from the BIOS 8x8 font,
// preserving every zero-bit pixel of the completed gameplay frame.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include "gameplay_game.hpp"
#include "gameplay_visual_assets.hpp"

namespace skyroads {
namespace gameplay_completion_raster_detail {

inline constexpr std::array<uint8_t, 8> glyph(char value) {
    switch (value) {
    case ' ':
        return {{0x00, 0x00, 0x00, 0x00,
                 0x00, 0x00, 0x00, 0x00}};
    case 'E':
        return {{0xFE, 0x62, 0x68, 0x78,
                 0x68, 0x62, 0xFE, 0x00}};
    case 'R':
        return {{0xFC, 0x66, 0x66, 0x7C,
                 0x6C, 0x66, 0xE6, 0x00}};
    case 'C':
        return {{0x3C, 0x66, 0xC0, 0xC0,
                 0xC0, 0x66, 0x3C, 0x00}};
    case 'T':
        return {{0xFC, 0xB4, 0x30, 0x30,
                 0x30, 0x30, 0x78, 0x00}};
    case 'a':
        return {{0x00, 0x00, 0x78, 0x0C,
                 0x7C, 0xCC, 0x76, 0x00}};
    case 'c':
        return {{0x00, 0x00, 0x78, 0xCC,
                 0xC0, 0xCC, 0x78, 0x00}};
    case 'd':
        return {{0x1C, 0x0C, 0x0C, 0x7C,
                 0xCC, 0xCC, 0x76, 0x00}};
    case 'e':
        return {{0x00, 0x00, 0x78, 0xCC,
                 0xFC, 0xC0, 0x78, 0x00}};
    case 'h':
        return {{0xE0, 0x60, 0x6C, 0x76,
                 0x66, 0x66, 0xE6, 0x00}};
    case 'l':
        return {{0x70, 0x30, 0x30, 0x30,
                 0x30, 0x30, 0x78, 0x00}};
    case 'm':
        return {{0x00, 0x00, 0xCC, 0xFE,
                 0xFE, 0xD6, 0xC6, 0x00}};
    case 'n':
        return {{0x00, 0x00, 0xF8, 0xCC,
                 0xCC, 0xCC, 0xCC, 0x00}};
    case 'o':
        return {{0x00, 0x00, 0x78, 0xCC,
                 0xCC, 0xCC, 0x78, 0x00}};
    case 'p':
        return {{0x00, 0x00, 0xDC, 0x66,
                 0x66, 0x7C, 0x60, 0xF0}};
    case 't':
        return {{0x10, 0x30, 0x7C, 0x30,
                 0x30, 0x34, 0x18, 0x00}};
    default:
        throw std::invalid_argument(
            "completion text uses an unavailable BIOS glyph");
    }
}

} // namespace gameplay_completion_raster_detail

inline void draw_gameplay_completion_text(
    IndexedFrame& frame,
    const GameplayCompletionDisplay& display,
    const char* text) {
    if (text == nullptr) {
        throw std::invalid_argument(
            "completion text pointer is null");
    }
    std::size_t x = display.x;
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        const auto rows =
            gameplay_completion_raster_detail::glyph(*cursor);
        for (std::size_t row = 0; row < rows.size(); ++row) {
            const std::size_t y =
                static_cast<std::size_t>(display.y) + row;
            if (y >= kFaithfulHeight) continue;
            for (std::size_t column = 0; column < 8; ++column) {
                const std::size_t pixel_x = x + column;
                if (pixel_x >= kFaithfulWidth) continue;
                if ((rows[row] & (0x80u >> column)) != 0) {
                    frame[y * kFaithfulWidth + pixel_x] =
                        static_cast<uint8_t>(display.color);
                }
            }
        }
        x += 8;
    }
}

} // namespace skyroads
