// Resolution-independent software UI canvas used by the launcher and the
// editor. Draws into an RGBA8 buffer presented by the GPU renderer.
// The glyphs are the public-domain VGA 8x8 BIOS font the original game
// used for its own text, scaled by integer factors.
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "gameplay_visual_assets.hpp"

namespace skyroads {

struct Rgba {
    std::uint8_t r = 0, g = 0, b = 0, a = 255;
};

inline Rgba rgb(std::uint32_t hex, std::uint8_t a = 255) {
    return {std::uint8_t(hex >> 16), std::uint8_t(hex >> 8), std::uint8_t(hex), a};
}

struct UiRect {
    int x = 0, y = 0, w = 0, h = 0;
    bool contains(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

class UiCanvas {
public:
    void resize(int width, int height);
    int width() const { return width_; }
    int height() const { return height_; }
    const std::vector<std::uint8_t>& pixels() const { return pixels_; }

    void clear(Rgba color);
    // All pixels fully transparent (an overlay drawn over other content).
    void clear_transparent();
    void line(int x0, int y0, int x1, int y1, Rgba color, int thickness = 1);
    void fill(UiRect r, Rgba color);              // alpha-blended
    void frame(UiRect r, Rgba color, int thickness = 1);
    void vertical_gradient(UiRect r, Rgba top, Rgba bottom);

    // Text in the 8x8 font; `scale` multiplies the glyph size. Returns the
    // advance width. Bytes are drawn as code page 437 characters.
    int text(int x, int y, const std::string& s, Rgba color, int scale = 1);
    static int text_width(const std::string& s, int scale = 1) {
        return int(s.size()) * 8 * scale;
    }
    // Draws text clipped (with an ellipsis) to max_width.
    void text_clipped(int x, int y, const std::string& s, Rgba color, int scale, int max_width);

    // Nearest-neighbour blit of an indexed 320x200 image (VGA 6-bit palette).
    void blit_indexed(UiRect dest, const IndexedFrame& pixels, const GameplayPalette& palette);
    // Nearest-neighbour blit of an RGBA image.
    void blit_rgba(UiRect dest, const std::vector<std::uint8_t>& rgba, int sw, int sh);
    // Nearest-neighbour blit of the (sx, sy, sw_region, sh_region) part of
    // an RGBA image of size sw x sh.
    void blit_rgba_region(UiRect dest, const std::vector<std::uint8_t>& rgba, int sw, int sh,
                          int sx, int sy, int sw_region, int sh_region);

private:
    void put(int x, int y, Rgba c) {
        if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
        std::uint8_t* p = &pixels_[(std::size_t(y) * std::size_t(width_) + std::size_t(x)) * 4];
        if (c.a == 255) {
            p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = 255;
        } else {
            const int a = c.a;
            p[0] = std::uint8_t((c.r * a + p[0] * (255 - a)) / 255);
            p[1] = std::uint8_t((c.g * a + p[1] * (255 - a)) / 255);
            p[2] = std::uint8_t((c.b * a + p[2] * (255 - a)) / 255);
            // On a transparent overlay the pixel becomes as opaque as what
            // was drawn on it.
            if (p[3] < c.a) p[3] = c.a;
        }
    }

    int width_ = 0, height_ = 0;
    std::vector<std::uint8_t> pixels_;
};

// Converts an indexed frame to RGBA (6-bit VGA palette expanded to 8-bit).
std::vector<std::uint8_t> indexed_to_rgba(const IndexedFrame& pixels, const GameplayPalette& palette);

} // namespace skyroads
