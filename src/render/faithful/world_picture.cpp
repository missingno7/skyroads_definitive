#include "world_picture.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace skyroads {

namespace {

struct Box {
    std::vector<std::array<int, 3>> colours;
    int range(int channel) const {
        int lo = 255, hi = 0;
        for (const auto& c : colours) {
            lo = std::min(lo, c[std::size_t(channel)]);
            hi = std::max(hi, c[std::size_t(channel)]);
        }
        return colours.empty() ? 0 : hi - lo;
    }
};

// Median cut over the picture's colours: splits the box with the widest
// channel range until there are `count` boxes; each box averages to one
// palette colour.
std::vector<std::array<int, 3>> median_cut(const RgbaImage& img, std::size_t count) {
    std::vector<Box> boxes(1);
    boxes[0].colours.reserve(img.pixels.size() / 4);
    for (std::size_t i = 0; i < img.pixels.size(); i += 4) {
        boxes[0].colours.push_back({img.pixels[i], img.pixels[i + 1], img.pixels[i + 2]});
    }
    while (boxes.size() < count) {
        std::size_t pick = boxes.size();
        int best = 0, channel = 0;
        for (std::size_t b = 0; b < boxes.size(); ++b) {
            if (boxes[b].colours.size() < 2) continue;
            for (int c = 0; c < 3; ++c) {
                const int r = boxes[b].range(c);
                if (r > best) {
                    best = r;
                    pick = b;
                    channel = c;
                }
            }
        }
        if (pick == boxes.size() || best == 0) break;  // fewer distinct colours than slots
        auto& v = boxes[pick].colours;
        const std::size_t mid = v.size() / 2;
        std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(mid), v.end(),
                         [channel](const auto& a, const auto& b) { return a[std::size_t(channel)] < b[std::size_t(channel)]; });
        Box upper;
        upper.colours.assign(v.begin() + std::ptrdiff_t(mid), v.end());
        v.resize(mid);
        boxes.push_back(std::move(upper));
    }
    std::vector<std::array<int, 3>> palette;
    for (const auto& b : boxes) {
        if (b.colours.empty()) continue;
        long sum[3] = {0, 0, 0};
        for (const auto& c : b.colours) {
            for (int k = 0; k < 3; ++k) sum[k] += c[std::size_t(k)];
        }
        const long n = long(b.colours.size());
        palette.push_back({int(sum[0] / n), int(sum[1] / n), int(sum[2] / n)});
    }
    return palette;
}

} // namespace

RgbaImage resize_exact(const RgbaImage& src, int width, int height) {
    RgbaImage out;
    out.width = width;
    out.height = height;
    out.pixels.assign(std::size_t(width) * std::size_t(height) * 4, 0);
    if (src.width <= 0 || src.height <= 0) return out;
    for (int y = 0; y < height; ++y) {
        const int ya = y * src.height / height;
        const int yb = std::max(ya + 1, (y + 1) * src.height / height);
        for (int x = 0; x < width; ++x) {
            const int xa = x * src.width / width;
            const int xb = std::max(xa + 1, (x + 1) * src.width / width);
            unsigned sum[4] = {0, 0, 0, 0};
            unsigned n = 0;
            for (int sy = ya; sy < std::min(yb, src.height); ++sy) {
                for (int sx = xa; sx < std::min(xb, src.width); ++sx) {
                    const std::uint8_t* p = &src.pixels[(std::size_t(sy) * std::size_t(src.width) + std::size_t(sx)) * 4];
                    for (int k = 0; k < 4; ++k) sum[k] += p[k];
                    ++n;
                }
            }
            std::uint8_t* o = &out.pixels[(std::size_t(y) * std::size_t(width) + std::size_t(x)) * 4];
            for (int k = 0; k < 4; ++k) o[k] = std::uint8_t(n ? sum[k] / n : 0);
        }
    }
    return out;
}

PictureArchive world_from_image(const RgbaImage& image) {
    // The 320x138 world is shown 1.2x taller: cover a 320x166 square-pixel
    // area, then squeeze it to 138 rows.
    const RgbaImage square = resize_cover(image, kWorldPictureWidth, 166);
    RgbaImage img = resize_exact(square, kWorldPictureWidth, kWorldPictureRows);
    // Transparency means black sky.
    for (std::size_t i = 0; i < img.pixels.size(); i += 4) {
        const unsigned a = img.pixels[i + 3];
        for (int k = 0; k < 3; ++k) img.pixels[i + std::size_t(k)] = std::uint8_t(img.pixels[i + std::size_t(k)] * a / 255);
        img.pixels[i + 3] = 255;
    }

    // 113 colours in VGA's 6-bit precision (local indices 1..113).
    std::vector<std::array<int, 3>> colours = median_cut(img, kWorldPaletteSize - 1);
    for (auto& c : colours) {
        for (auto& v : c) v = (v * 63 + 127) / 255;
    }
    PictureArchive archive;
    archive.palette.assign(kWorldPaletteSize, PicturePaletteColor{});
    archive.ega_colors.assign(kWorldPaletteSize, 0);
    for (std::size_t i = 0; i < colours.size(); ++i) {
        archive.palette[i + 1] = {std::uint8_t(colours[i][0]), std::uint8_t(colours[i][1]),
                                  std::uint8_t(colours[i][2])};
    }
    auto nearest = [&](int r, int g, int b) {
        std::size_t best = 0;
        long best_d = -1;
        for (std::size_t i = 0; i < colours.size(); ++i) {
            const long dr = (colours[i][0] * 255 / 63) - r, dg = (colours[i][1] * 255 / 63) - g,
                       db = (colours[i][2] * 255 / 63) - b;
            const long d = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
            if (best_d < 0 || d < best_d) {
                best_d = d;
                best = i;
            }
        }
        return best;
    };

    IndexedPicture picture;
    picture.destination_offset = 0;
    picture.lines = std::uint16_t(kWorldPictureRows);
    picture.line_length = std::uint16_t(kWorldPictureWidth);
    picture.pixels.resize(std::size_t(kWorldPictureWidth) * kWorldPictureRows);
    // Floyd-Steinberg at half strength: smooth gradients without the
    // noise a full-strength diffusion adds at this resolution.
    std::vector<float> err(std::size_t(kWorldPictureWidth + 2) * 2 * 3, 0.0f);
    auto e = [&](int row, int x, int k) -> float& {
        return err[(std::size_t(row & 1) * std::size_t(kWorldPictureWidth + 2) + std::size_t(x + 1)) * 3 + std::size_t(k)];
    };
    for (int y = 0; y < kWorldPictureRows; ++y) {
        for (int x = -1; x <= kWorldPictureWidth; ++x) {
            for (int k = 0; k < 3; ++k) e(y + 1, x, k) = 0.0f;
        }
        for (int x = 0; x < kWorldPictureWidth; ++x) {
            const std::uint8_t* p = &img.pixels[(std::size_t(y) * kWorldPictureWidth + std::size_t(x)) * 4];
            float want[3];
            for (int k = 0; k < 3; ++k) want[k] = std::clamp(p[k] + e(y, x, k), 0.0f, 255.0f);
            const std::size_t i = colours.empty() ? 0 : nearest(int(want[0]), int(want[1]), int(want[2]));
            picture.pixels[std::size_t(y) * kWorldPictureWidth + std::size_t(x)] = std::uint8_t(i + 1);
            for (int k = 0; k < 3; ++k) {
                const float got = colours.empty() ? 0.0f : float(colours[i][std::size_t(k)] * 255 / 63);
                const float d = (want[k] - got) * 0.5f;
                e(y, x + 1, k) += d * 7.0f / 16.0f;
                e(y + 1, x - 1, k) += d * 3.0f / 16.0f;
                e(y + 1, x, k) += d * 5.0f / 16.0f;
                e(y + 1, x + 1, k) += d * 1.0f / 16.0f;
            }
        }
    }
    archive.pictures.push_back(std::move(picture));
    return archive;
}

} // namespace skyroads
