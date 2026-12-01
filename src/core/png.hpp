// Minimal PNG reader for pack pictures (title images, backgrounds).
// Independently authored on the project's own inflate. Reads every
// non-interlaced PNG colour type and bit depth into 8-bit RGBA.
#pragma once

#include <cstdint>
#include <vector>

namespace skyroads {

struct RgbaImage {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels;  // RGBA, row-major
};

// Throws std::runtime_error with a short reason when the file can't be read.
RgbaImage decode_png(const std::vector<std::uint8_t>& bytes);

// Box-filtered resize into an exact size, covering it (centre crop) so the
// picture keeps its proportions.
RgbaImage resize_cover(const RgbaImage& image, int width, int height);

} // namespace skyroads
