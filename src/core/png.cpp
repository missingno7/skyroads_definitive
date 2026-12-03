#include "png.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#include "hash.hpp"
#include "inflate.hpp"

namespace skyroads {

namespace {

std::uint32_t be32(const std::uint8_t* p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}

std::uint32_t adler32(const std::vector<std::uint8_t>& bytes) {
    std::uint32_t a = 1, b = 0;
    for (const std::uint8_t byte : bytes) {
        a = (a + byte) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

int paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    if (pa <= pb && pa <= pc) return a;
    return pb <= pc ? b : c;
}

} // namespace

RgbaImage decode_png(const std::vector<std::uint8_t>& b) {
    static const std::uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (b.size() < 8 || std::memcmp(b.data(), kSignature, 8) != 0) throw std::runtime_error("not a PNG picture");
    std::uint32_t width = 0, height = 0;
    int depth = 0, colour = 0, interlace = 0;
    std::vector<std::uint8_t> idat;
    std::vector<std::uint8_t> palette;      // RGB triples
    std::vector<std::uint8_t> palette_alpha;
    int key[3] = {-1, -1, -1};             // tRNS colour key (grey or RGB)
    std::size_t p = 8;
    bool ended = false;
    while (p + 12 <= b.size() && !ended) {
        const std::uint32_t length = be32(&b[p]);
        if (length > b.size() - p - 12) throw std::runtime_error("PNG is cut short");
        const std::uint8_t* type = &b[p + 4];
        const std::uint8_t* data = &b[p + 8];
        if (crc32(type, length + 4) != be32(data + length)) throw std::runtime_error("PNG is damaged");
        if (std::memcmp(type, "IHDR", 4) == 0 && length >= 13) {
            width = be32(data);
            height = be32(data + 4);
            depth = data[8];
            colour = data[9];
            interlace = data[12];
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            palette.assign(data, data + length);
        } else if (std::memcmp(type, "tRNS", 4) == 0) {
            if (colour == 3) palette_alpha.assign(data, data + length);
            else if (colour == 0 && length >= 2) key[0] = (data[0] << 8) | data[1];
            else if (colour == 2 && length >= 6) {
                for (int i = 0; i < 3; ++i) key[i] = (data[2 * i] << 8) | data[2 * i + 1];
            }
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), data, data + length);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            ended = true;
        }
        p += 12 + length;
    }
    if (width == 0 || height == 0) throw std::runtime_error("PNG has no usable size");
    if (width > kPngMaxSide || height > kPngMaxSide || std::uint64_t(width) * height > kPngMaxPixels) {
        throw std::runtime_error("the picture is too large");
    }
    if (interlace != 0) throw std::runtime_error("interlaced PNGs aren't supported");
    int channels = 0;
    switch (colour) {
    case 0: channels = 1; break;
    case 2: channels = 3; break;
    case 3: channels = 1; break;
    case 4: channels = 2; break;
    case 6: channels = 4; break;
    default: throw std::runtime_error("unknown PNG colour type");
    }
    const bool depth_ok = depth == 8 || depth == 16 || ((colour == 0 || colour == 3) && (depth == 1 || depth == 2 || depth == 4));
    if (!depth_ok) throw std::runtime_error("unsupported PNG bit depth");
    if (colour == 3 && palette.empty()) throw std::runtime_error("PNG palette is missing");
    if (idat.size() < 6) throw std::runtime_error("PNG has no picture data");

    // zlib wrapper: 2-byte header, deflate, 4-byte Adler-32.
    const std::size_t bits_per_pixel = std::size_t(channels) * std::size_t(depth);
    const std::size_t stride = (std::size_t(width) * bits_per_pixel + 7) / 8;
    if ((idat[0] & 0x0Fu) != 8 || ((unsigned(idat[0]) << 8) | idat[1]) % 31u != 0 || (idat[1] & 0x20u) != 0) {
        throw std::runtime_error("PNG picture data is not zlib data");
    }
    const std::size_t needed = (stride + 1) * height;
    const std::vector<std::uint8_t> raw = inflate_raw(idat.data() + 2, idat.size() - 6, needed);
    if (raw.size() != needed) throw std::runtime_error("PNG picture data is short");
    if (adler32(raw) != be32(idat.data() + idat.size() - 4)) throw std::runtime_error("PNG picture data is damaged");

    // Undo the row filters.
    const std::size_t bpp = std::max<std::size_t>(1, bits_per_pixel / 8);
    std::vector<std::uint8_t> rows(stride * height);
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t filter = raw[y * (stride + 1)];
        const std::uint8_t* in = &raw[y * (stride + 1) + 1];
        std::uint8_t* out = &rows[y * stride];
        const std::uint8_t* up = y ? &rows[(y - 1) * stride] : nullptr;
        for (std::size_t x = 0; x < stride; ++x) {
            const int a = x >= bpp ? out[x - bpp] : 0;
            const int u = up ? up[x] : 0;
            const int c = (up && x >= bpp) ? up[x - bpp] : 0;
            int v = in[x];
            switch (filter) {
            case 0: break;
            case 1: v += a; break;
            case 2: v += u; break;
            case 3: v += (a + u) / 2; break;
            case 4: v += paeth(a, u, c); break;
            default: throw std::runtime_error("PNG row filter is invalid");
            }
            out[x] = std::uint8_t(v);
        }
    }

    RgbaImage img;
    img.width = int(width);
    img.height = int(height);
    img.pixels.resize(std::size_t(width) * height * 4);
    auto sample = [&](const std::uint8_t* row, std::size_t index) -> int {
        // The index-th sample of a row, scaled to its own depth.
        if (depth == 8) return row[index];
        if (depth == 16) return (row[index * 2] << 8) | row[index * 2 + 1];
        const std::size_t bit = index * std::size_t(depth);
        const int shift = 8 - depth - int(bit % 8);
        return (row[bit / 8] >> shift) & ((1 << depth) - 1);
    };
    auto to8 = [&](int v) -> std::uint8_t {
        if (depth == 16) return std::uint8_t(v >> 8);
        if (depth < 8 && colour != 3) return std::uint8_t(v * 255 / ((1 << depth) - 1));
        return std::uint8_t(v);
    };
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t* row = &rows[y * stride];
        for (std::uint32_t x = 0; x < width; ++x) {
            std::uint8_t* o = &img.pixels[(std::size_t(y) * width + x) * 4];
            const std::size_t s = std::size_t(x) * std::size_t(channels);
            switch (colour) {
            case 0: {
                const int g = sample(row, s);
                o[0] = o[1] = o[2] = to8(g);
                o[3] = g == key[0] ? 0 : 255;
                break;
            }
            case 2: {
                const int r = sample(row, s), g = sample(row, s + 1), bl = sample(row, s + 2);
                o[0] = to8(r);
                o[1] = to8(g);
                o[2] = to8(bl);
                o[3] = (r == key[0] && g == key[1] && bl == key[2]) ? 0 : 255;
                break;
            }
            case 3: {
                const std::size_t i = std::size_t(sample(row, s));
                if (i * 3 + 2 >= palette.size()) throw std::runtime_error("PNG colour outside its palette");
                o[0] = palette[i * 3];
                o[1] = palette[i * 3 + 1];
                o[2] = palette[i * 3 + 2];
                o[3] = i < palette_alpha.size() ? palette_alpha[i] : 255;
                break;
            }
            case 4:
                o[0] = o[1] = o[2] = to8(sample(row, s));
                o[3] = to8(sample(row, s + 1));
                break;
            case 6:
                for (int k = 0; k < 4; ++k) o[k] = to8(sample(row, s + std::size_t(k)));
                break;
            }
        }
    }
    return img;
}

RgbaImage resize_cover(const RgbaImage& src, int width, int height) {
    RgbaImage out;
    out.width = width;
    out.height = height;
    if (width <= 0 || height <= 0) return {};
    out.pixels.assign(std::size_t(width) * std::size_t(height) * 4, 0);
    if (src.width <= 0 || src.height <= 0) return out;
    // Source window with the target's proportions, centred.
    double sw = src.width, sh = src.height;
    if (sw * height > sh * width) sw = sh * width / height;
    else sh = sw * height / width;
    const double x0 = (src.width - sw) / 2.0, y0 = (src.height - sh) / 2.0;
    for (int y = 0; y < height; ++y) {
        const int ya = int(y0 + sh * y / height), yb = std::max(ya + 1, int(y0 + sh * (y + 1) / height));
        for (int x = 0; x < width; ++x) {
            const int xa = int(x0 + sw * x / width), xb = std::max(xa + 1, int(x0 + sw * (x + 1) / width));
            unsigned sum[4] = {0, 0, 0, 0};
            unsigned n = 0;
            for (int sy = ya; sy < std::min(yb, src.height); ++sy) {
                for (int sx = xa; sx < std::min(xb, src.width); ++sx) {
                    const std::uint8_t* p = &src.pixels[(std::size_t(sy) * src.width + sx) * 4];
                    for (int k = 0; k < 4; ++k) sum[k] += p[k];
                    ++n;
                }
            }
            std::uint8_t* o = &out.pixels[(std::size_t(y) * width + x) * 4];
            for (int k = 0; k < 4; ++k) o[k] = std::uint8_t(n ? sum[k] / n : 0);
        }
    }
    return out;
}

} // namespace skyroads
