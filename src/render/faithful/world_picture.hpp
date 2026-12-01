// Map backgrounds: a picture of your own turned into an original-style world
// picture (320x138, 113 colours of the 114-colour world palette band), so
// it is drawn exactly like the original worlds in faithful and enhanced
// presentation alike.
#pragma once

#include "picture_archive.hpp"
#include "png.hpp"

namespace skyroads {

inline constexpr int kWorldPictureWidth = 320;
inline constexpr int kWorldPictureRows = 138;
inline constexpr std::size_t kWorldPaletteSize = 114;  // WORLD*.LZS palette band

// Covers the world area with the picture (centre crop, VGA 4:3 display, so
// pixels are 1.2 times taller than wide), reduces it to 113 VGA colours
// (6-bit) with light error diffusion, and packages it like a WORLD archive.
// Local index 0 is never used: the original draws it as road colour 0.
PictureArchive world_from_image(const RgbaImage& image);

// Plain box-filtered resize to an exact size (no crop).
RgbaImage resize_exact(const RgbaImage& image, int width, int height);

} // namespace skyroads
