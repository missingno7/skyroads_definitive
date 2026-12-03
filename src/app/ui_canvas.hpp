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
    bool operator==(const UiRect& o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
    bool operator!=(const UiRect& o) const { return !(*this == o); }
};

class UiCanvas {
public:
    void resize(int width, int height);
    int width() const { return width_; }
    int height() const { return height_; }
    const std::vector<std::uint8_t>& pixels() const { return pixels_; }
    // Changes whenever anything is drawn on the canvas, unique among all
    // canvases: the renderer uploads a canvas again only when it changed.
    std::uint64_t version() const { return version_; }

    void clear(Rgba color);
    // All pixels fully transparent (an overlay drawn over other content).
    void clear_transparent();
    void line(int x0, int y0, int x1, int y1, Rgba color, int thickness = 1);
    void fill(UiRect r, Rgba color);              // alpha-blended
    // A convex polygon (pixel centres inside it), alpha-blended once per
    // pixel. Corners in pixels, either winding.
    void fill_convex(const float* xs, const float* ys, int count, Rgba color);
    void frame(UiRect r, Rgba color, int thickness = 1);
    void vertical_gradient(UiRect r, Rgba top, Rgba bottom);

    // Text in the 8x8 font; `scale` multiplies the glyph size. Returns the
    // advance width. The text is UTF-8 and each character is one glyph: its
    // own in the font (code page 437), the plain letter for an accented one
    // the font lacks, '?' for anything else. A byte that is not UTF-8 is the
    // glyph of that number (the views' own symbols are written so).
    int text(int x, int y, const std::string& s, Rgba color, int scale = 1);
    static int text_width(const std::string& s, int scale = 1) { return int(length(s)) * 8 * scale; }
    // Characters in a text, and the byte at which character `n` starts (the
    // text's size when it has no more).
    static std::size_t length(const std::string& s);
    static std::size_t offset(const std::string& s, std::size_t n);
    // Typed text as a name keeps it: the characters the font can show.
    static std::string typed(const std::string& s);
    // Removes the last character (Backspace).
    static void erase_last(std::string& s);
    // A text shortened to max_width: whole characters, then an ellipsis.
    static std::string clipped(const std::string& s, int scale, int max_width);
    // Draws text clipped (with an ellipsis) to max_width.
    void text_clipped(int x, int y, const std::string& s, Rgba color, int scale, int max_width);
    // The same for a list row whose whole text is shown beside the list
    // (the selected map's name in the details): shortening it is expected,
    // so it is not reported as a problem.
    void text_list_item(int x, int y, const std::string& s, Rgba color, int scale, int max_width) {
        const std::size_t kept = text_problems_.size();
        text_clipped(x, y, s, color, scale, max_width);
        text_problems_.resize(kept);
    }
    // Splits text into lines no wider than max_width, breaking at spaces
    // (a word longer than a line is broken inside it).
    static std::vector<std::string> wrap(const std::string& s, int scale, int max_width);
    // Draws text wrapped to max_width in at most max_lines lines, line_height
    // apart; if it needs more, the last line is shortened with an ellipsis.
    // Returns the lines drawn.
    int text_wrapped(int x, int y, const std::string& s, Rgba color, int scale, int max_width, int max_lines,
                     int line_height);

    // Texts that did not fit since the last call: shortened with an
    // ellipsis, or running off the canvas. For layout checks (the UI
    // gallery); drawing is unaffected.
    // A text a view had to leave out (e.g. a footer hint with no room).
    void note_text_problem(std::string what) {
        if (text_problems_.size() < 256) text_problems_.push_back(std::move(what));
    }
    std::vector<std::string> take_text_problems() {
        std::vector<std::string> out;
        out.swap(text_problems_);
        return out;
    }

    // Nearest-neighbour blit of an RGBA image.
    void blit_rgba(UiRect dest, const std::vector<std::uint8_t>& rgba, int sw, int sh);
    // Nearest-neighbour blit of the (sx, sy, sw_region, sh_region) part of
    // an RGBA image of size sw x sh.
    void blit_rgba_region(UiRect dest, const std::vector<std::uint8_t>& rgba, int sw, int sh,
                          int sx, int sy, int sw_region, int sh_region);

    // Drawing is limited to `r` until clear_clip() (a scrolled list drawing
    // rows that are partly outside it). Texts running past a clip are not
    // reported as problems.
    void set_clip(UiRect r) { clip_ = r; clipping_ = true; }
    void clear_clip() { clipping_ = false; }

private:
    // The part of `r` that may be drawn (the canvas, and the clip when
    // clipping); false when nothing is left.
    bool drawable(UiRect& r) const {
        int x0 = std::max(0, r.x), y0 = std::max(0, r.y);
        int x1 = std::min(width_, r.x + r.w), y1 = std::min(height_, r.y + r.h);
        if (clipping_) {
            x0 = std::max(x0, clip_.x);
            y0 = std::max(y0, clip_.y);
            x1 = std::min(x1, clip_.x + clip_.w);
            y1 = std::min(y1, clip_.y + clip_.h);
        }
        r = {x0, y0, x1 - x0, y1 - y0};
        return r.w > 0 && r.h > 0;
    }
    // put() for a pixel known to be drawable.
    static void blend(std::uint8_t* p, Rgba c) {
        if (c.a == 255) {
            p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = 255;
        } else {
            const int a = c.a;
            p[0] = std::uint8_t((c.r * a + p[0] * (255 - a)) / 255);
            p[1] = std::uint8_t((c.g * a + p[1] * (255 - a)) / 255);
            p[2] = std::uint8_t((c.b * a + p[2] * (255 - a)) / 255);
            p[3] = std::uint8_t(a + p[3] * (255 - a) / 255);
        }
    }

    void put(int x, int y, Rgba c) {
        if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
        if (clipping_ && !clip_.contains(x, y)) return;
        std::uint8_t* p = &pixels_[(std::size_t(y) * std::size_t(width_) + std::size_t(x)) * 4];
        if (c.a == 255) {
            p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = 255;
        } else {
            const int a = c.a;
            p[0] = std::uint8_t((c.r * a + p[0] * (255 - a)) / 255);
            p[1] = std::uint8_t((c.g * a + p[1] * (255 - a)) / 255);
            p[2] = std::uint8_t((c.b * a + p[2] * (255 - a)) / 255);
            // Over: on an overlay (transparent where nothing is drawn) the
            // colour stays premultiplied by its coverage, so it can be
            // blended over the picture beneath.
            p[3] = std::uint8_t(a + p[3] * (255 - a) / 255);
        }
    }

    void touch() {
        static std::uint64_t next = 0;
        version_ = ++next;
    }

    int width_ = 0, height_ = 0;
    std::uint64_t version_ = 0;
    std::vector<std::uint8_t> pixels_;
    UiRect clip_{};
    bool clipping_ = false;
    std::vector<std::string> text_problems_;
};

// Converts an indexed frame to RGBA (6-bit VGA palette expanded to 8-bit).
std::vector<std::uint8_t> indexed_to_rgba(const IndexedFrame& pixels, const GameplayPalette& palette);

} // namespace skyroads
