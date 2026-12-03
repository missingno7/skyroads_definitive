#include "ui_canvas.hpp"

#include <cstring>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "../../third_party/font8x8/vga_rom_8x8.h"

namespace skyroads {

namespace {
std::uint8_t vga8(std::uint8_t six) { return std::uint8_t((six & 63u) * 255u / 63u); }
} // namespace

void UiCanvas::resize(int width, int height) {
    touch();
    width_ = std::max(1, width);
    height_ = std::max(1, height);
    pixels_.assign(std::size_t(width_) * std::size_t(height_) * 4u, 0);
}

void UiCanvas::clear(Rgba c) {
    touch();
    for (std::size_t i = 0; i < pixels_.size(); i += 4) {
        pixels_[i] = c.r; pixels_[i + 1] = c.g; pixels_[i + 2] = c.b; pixels_[i + 3] = 255;
    }
}

void UiCanvas::clear_transparent() {
    touch();
    std::fill(pixels_.begin(), pixels_.end(), std::uint8_t(0));
}

void UiCanvas::fill_convex(const float* xs, const float* ys, int count, Rgba c) {
    touch();
    if (count < 3) return;
    float top = ys[0], bottom = ys[0];
    for (int i = 1; i < count; ++i) {
        top = std::min(top, ys[i]);
        bottom = std::max(bottom, ys[i]);
    }
    const int y0 = std::max(0, int(std::ceil(top - 0.5f)));
    const int y1 = std::min(height_ - 1, int(std::floor(bottom - 0.5f)));
    for (int y = y0; y <= y1; ++y) {
        // Where the row's centre line crosses the outline: the span between.
        const float yc = float(y) + 0.5f;
        float left = 1e30f, right = -1e30f;
        for (int i = 0; i < count; ++i) {
            const int j = (i + 1) % count;
            const float ya = ys[i], yb = ys[j];
            if ((yc < std::min(ya, yb)) || (yc > std::max(ya, yb)) || ya == yb) continue;
            const float x = xs[i] + (xs[j] - xs[i]) * (yc - ya) / (yb - ya);
            left = std::min(left, x);
            right = std::max(right, x);
        }
        if (left > right) continue;
        const int xa = std::max(0, int(std::ceil(left - 0.5f)));
        const int xb = std::min(width_ - 1, int(std::floor(right - 0.5f)));
        for (int x = xa; x <= xb; ++x) put(x, y, c);
    }
}

void UiCanvas::line(int x0, int y0, int x1, int y1, Rgba c, int thickness) {
    touch();
    const int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0);
    const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    const int half = std::max(0, thickness - 1) / 2;
    for (int guard = 0; guard < 100000; ++guard) {
        for (int oy = -half; oy < thickness - half; ++oy) {
            for (int ox = -half; ox < thickness - half; ++ox) put(x0 + ox, y0 + oy, c);
        }
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void UiCanvas::fill(UiRect r, Rgba c) {
    touch();
    // Clipped once, then row by row (the UI's most used call: whole-screen
    // backgrounds and gradients go through it).
    if (!drawable(r)) return;
    for (int y = r.y; y < r.y + r.h; ++y) {
        std::uint8_t* p = &pixels_[(std::size_t(y) * std::size_t(width_) + std::size_t(r.x)) * 4];
        if (c.a == 255) {
            const std::uint8_t px[4] = {c.r, c.g, c.b, 255};
            for (int x = 0; x < r.w; ++x, p += 4) std::memcpy(p, px, 4);
        } else {
            for (int x = 0; x < r.w; ++x, p += 4) blend(p, c);
        }
    }
}

void UiCanvas::frame(UiRect r, Rgba c, int t) {
    fill({r.x, r.y, r.w, t}, c);
    fill({r.x, r.y + r.h - t, r.w, t}, c);
    fill({r.x, r.y + t, t, r.h - 2 * t}, c);
    fill({r.x + r.w - t, r.y + t, t, r.h - 2 * t}, c);
}

void UiCanvas::vertical_gradient(UiRect r, Rgba top, Rgba bottom) {
    for (int y = 0; y < r.h; ++y) {
        const int k = r.h > 1 ? y * 255 / (r.h - 1) : 0;
        const Rgba c{std::uint8_t((top.r * (255 - k) + bottom.r * k) / 255),
                     std::uint8_t((top.g * (255 - k) + bottom.g * k) / 255),
                     std::uint8_t((top.b * (255 - k) + bottom.b * k) / 255), 255};
        fill({r.x, r.y + y, r.w, 1}, c);
    }
}

int UiCanvas::text(int x, int y, const std::string& s, Rgba color, int scale) {
    touch();
    if (!s.empty() && !clipping_ &&
        (x < 0 || y < 0 || x + text_width(s, scale) > width_ || y + 8 * scale > height_) &&
        text_problems_.size() < 256) {
        text_problems_.push_back("off canvas: " + s);
    }
    int cx = x;
    for (const char ch : s) {
        const unsigned code = static_cast<unsigned char>(ch);
        for (int row = 0; row < 8; ++row) {
            const std::uint8_t bits = sky_vga_rom_font_8x8[code][row];
            if (!bits) continue;
            for (int col = 0; col < 8; ++col) {
                if (!(bits & (0x80u >> col))) continue;
                for (int dy = 0; dy < scale; ++dy) {
                    for (int dx = 0; dx < scale; ++dx) put(cx + col * scale + dx, y + row * scale + dy, color);
                }
            }
        }
        cx += 8 * scale;
    }
    return cx - x;
}

std::vector<std::string> UiCanvas::wrap(const std::string& s, int scale, int max_width) {
    const std::size_t max_chars = std::size_t(std::max(1, max_width / (8 * std::max(1, scale))));
    std::vector<std::string> lines;
    std::string line;
    std::size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && s[i] == ' ') ++i;
        std::size_t end = s.find(' ', i);
        if (end == std::string::npos) end = s.size();
        std::string word = s.substr(i, end - i);
        i = end;
        if (word.empty()) break;
        if (!line.empty() && line.size() + 1 + word.size() <= max_chars) {
            line += ' ' + word;
            continue;
        }
        if (!line.empty()) lines.push_back(std::move(line));
        line.clear();
        while (word.size() > max_chars) {  // longer than a line: broken inside
            lines.push_back(word.substr(0, max_chars));
            word.erase(0, max_chars);
        }
        line = std::move(word);
    }
    if (!line.empty()) lines.push_back(std::move(line));
    return lines;
}

int UiCanvas::text_wrapped(int x, int y, const std::string& s, Rgba color, int scale, int max_width,
                           int max_lines, int line_height) {
    if (max_lines <= 0) return 0;
    std::vector<std::string> lines = wrap(s, scale, max_width);
    if (int(lines.size()) > max_lines) {
        std::string rest;
        for (std::size_t k = std::size_t(max_lines - 1); k < lines.size(); ++k) {
            rest += (rest.empty() ? "" : " ") + lines[k];
        }
        lines.resize(std::size_t(max_lines));
        lines.back() = rest;
    }
    for (std::size_t k = 0; k < lines.size(); ++k) {
        text_clipped(x, y + int(k) * line_height, lines[k], color, scale, max_width);
    }
    return int(lines.size());
}

void UiCanvas::text_clipped(int x, int y, const std::string& s, Rgba color, int scale, int max_width) {
    const int max_chars = max_width / (8 * scale);
    if (int(s.size()) > max_chars && text_problems_.size() < 256) text_problems_.push_back("shortened: " + s);
    if (max_chars <= 0) return;
    if (int(s.size()) <= max_chars) {
        text(x, y, s, color, scale);
    } else if (max_chars > 3) {
        text(x, y, s.substr(0, std::size_t(max_chars - 3)) + "...", color, scale);
    } else {
        text(x, y, s.substr(0, std::size_t(max_chars)), color, scale);
    }
}

void UiCanvas::blit_indexed(UiRect d, const IndexedFrame& pixels, const GameplayPalette& palette) {
    touch();
    if (d.w <= 0 || d.h <= 0) return;
    for (int y = std::max(0, d.y); y < std::min(height_, d.y + d.h); ++y) {
        const int sy = (y - d.y) * int(kFaithfulHeight) / d.h;
        for (int x = std::max(0, d.x); x < std::min(width_, d.x + d.w); ++x) {
            const int sx = (x - d.x) * int(kFaithfulWidth) / d.w;
            const auto& c = palette[pixels[std::size_t(sy) * kFaithfulWidth + std::size_t(sx)]];
            put(x, y, {vga8(c.red), vga8(c.green), vga8(c.blue), 255});
        }
    }
}

void UiCanvas::blit_rgba(UiRect d, const std::vector<std::uint8_t>& rgba, int sw, int sh) {
    if (d.w <= 0 || d.h <= 0 || sw <= 0 || sh <= 0 ||
        rgba.size() < std::size_t(sw) * std::size_t(sh) * 4u) {
        return;
    }
    blit_rgba_region(d, rgba, sw, sh, 0, 0, sw, sh);
}

void UiCanvas::blit_rgba_region(UiRect d, const std::vector<std::uint8_t>& rgba, int sw, int sh,
                                int sx, int sy, int rw, int rh) {
    if (d.w <= 0 || d.h <= 0 || rw <= 0 || rh <= 0 || sx < 0 || sy < 0 || sx + rw > sw ||
        sy + rh > sh || rgba.size() < std::size_t(sw) * std::size_t(sh) * 4u) {
        return;
    }
    touch();
    UiRect r = d;
    if (!drawable(r)) return;
    // The source column of each destination column, worked out once.
    std::vector<int> column(std::size_t(r.w));
    for (int x = 0; x < r.w; ++x) column[std::size_t(x)] = sx + (r.x + x - d.x) * rw / d.w;
    for (int y = r.y; y < r.y + r.h; ++y) {
        const int py = sy + (y - d.y) * rh / d.h;
        const std::uint8_t* src = &rgba[std::size_t(py) * std::size_t(sw) * 4];
        std::uint8_t* p = &pixels_[(std::size_t(y) * std::size_t(width_) + std::size_t(r.x)) * 4];
        for (int x = 0; x < r.w; ++x, p += 4) {
            const std::uint8_t* q = src + std::size_t(column[std::size_t(x)]) * 4;
            blend(p, {q[0], q[1], q[2], q[3]});
        }
    }
}

std::vector<std::uint8_t> indexed_to_rgba(const IndexedFrame& pixels, const GameplayPalette& palette) {
    std::vector<std::uint8_t> out(pixels.size() * 4);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        const auto& c = palette[pixels[i]];
        out[i * 4] = vga8(c.red);
        out[i * 4 + 1] = vga8(c.green);
        out[i * 4 + 2] = vga8(c.blue);
        out[i * 4 + 3] = 255;
    }
    return out;
}

} // namespace skyroads
