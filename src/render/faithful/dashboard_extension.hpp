// Widescreen cockpit: the original 320-pixel dashboard (DASHBRD, rows
// 129..199) with generated left and right extensions.
//
// The original is kept pixel for pixel. The extensions continue its outer
// surfaces: the facets met at each edge (found by averaging out the
// dithering), the seams between them (followed outward along their own
// slopes, the rim against the sky included) and their shading, drawn with
// the dashboard's own colours in the original's 50% checkerboard dither, in
// phase with it. Nothing is added: no instruments, lights or decoration.
// The extensions are generated at run time from the installed game's own
// dashboard; no artwork is stored.
#pragma once

#include <cstdint>
#include <vector>

#include "picture_archive.hpp"

namespace skyroads {

inline constexpr int kDashboardRows = 71;    // rows 129..199
inline constexpr int kDashboardWidth = 320;

struct WideDashboard {
    int extension = 0;  // pixels added on each side
    // width() x kDashboardRows local dashboard indices; 0 = transparent
    // (the world shows through, as in the original's top rows).
    std::vector<std::uint8_t> pixels;

    int width() const { return kDashboardWidth + 2 * extension; }
    std::uint8_t at(int x, int y) const { return pixels[std::size_t(y) * std::size_t(width()) + std::size_t(x)]; }
};

// `dashboard` is the DASHBRD VGA picture (320x71, local indices, 0 =
// transparent) and `palette` its colours.
WideDashboard extend_dashboard(const IndexedPicture& dashboard, const std::vector<PicturePaletteColor>& palette,
                               int extension);

} // namespace skyroads
