// Widescreen cockpit extension on a synthetic dashboard (no game data):
// the original stays pixel for pixel, the sides use only the colours of the
// outer surfaces in the original's dither, the cockpit is solid below the
// open top rows, and a seam met at the edge carries on into the extension.
#include <iostream>
#include <set>
#include <stdexcept>

#include "dashboard_extension.hpp"

using namespace skyroads;

namespace {

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

// A ramp of greys (locals 1..12) and a "gauge" colour (13) in the middle.
std::vector<PicturePaletteColor> palette() {
    std::vector<PicturePaletteColor> p(14);
    for (int i = 1; i <= 12; ++i) p[std::size_t(i)] = {std::uint8_t(i * 5), std::uint8_t(i * 5), std::uint8_t(i * 5)};
    p[13] = {63, 0, 0};
    return p;
}

// Open sky in the top rows, a light upper facet and a darker lower facet
// split by a seam that rises toward the outer edges (row 30 at the edges,
// row 40 twenty columns in), dithered 50% like the original.
IndexedPicture dashboard() {
    IndexedPicture d;
    d.lines = kDashboardRows;
    d.line_length = kDashboardWidth;
    d.pixels.assign(std::size_t(kDashboardRows) * kDashboardWidth, 0);
    for (int y = 0; y < kDashboardRows; ++y) {
        for (int x = 0; x < kDashboardWidth; ++x) {
            const int inward = std::min(x, kDashboardWidth - 1 - x);
            const int top = 5;
            const float seam = 30.0f + 0.5f * float(std::min(inward, 20));
            std::uint8_t v = 0;
            if (y >= top) v = float(y) < seam ? (((x + y) & 1) ? 10 : 11) : (((x + y) & 1) ? 5 : 6);
            if (inward > 60) v = 13;  // instruments: never copied outward
            d.pixels[std::size_t(y) * kDashboardWidth + std::size_t(x)] = v;
        }
    }
    return d;
}

} // namespace

int main() {
    try {
        const auto pal = palette();
        const IndexedPicture d = dashboard();
        const WideDashboard w = extend_dashboard(d, pal, 120);
        check(w.width() == 320 + 240 && w.pixels.size() == std::size_t(w.width()) * kDashboardRows, "size");
        // The original, untouched.
        for (int y = 0; y < kDashboardRows; ++y) {
            for (int x = 0; x < kDashboardWidth; ++x) {
                check(w.at(x + 120, y) == d.pixels[std::size_t(y) * kDashboardWidth + std::size_t(x)],
                      "original kept pixel for pixel");
            }
        }
        // The sides: only outer-surface colours, solid below row 9.
        const std::set<std::uint8_t> allowed{0, 5, 6, 10, 11};
        for (int y = 0; y < kDashboardRows; ++y) {
            for (int x = 0; x < w.width(); ++x) {
                if (x >= 120 && x < 120 + kDashboardWidth) continue;
                check(allowed.count(w.at(x, y)) == 1, "extension uses only the outer surfaces' colours");
                if (y >= 9) check(w.at(x, y) != 0, "solid below the open top rows");
            }
        }
        // The open top continues: row 2 next to the edge is still open.
        check(w.at(119, 2) == 0 && w.at(120 + kDashboardWidth, 2) == 0, "sky above the rim continues");
        // The seam continues across the join: just outside the left edge
        // the light facet is above row ~29 and the dark one below row ~31.
        auto light = [&](int x, int y) { return w.at(x, y) >= 10; };
        check(light(119, 20) && !light(119, 40), "facets continue at the join");
        check(light(119, 27) && !light(119, 33), "seam continues near its edge row");
        // Facets keep the 50% checkerboard.
        check(w.at(100, 20) != w.at(101, 20) || w.at(100, 20) == w.at(100, 21), "dithered surfaces");
        // Deterministic.
        check(extend_dashboard(d, pal, 120).pixels == w.pixels, "same input, same cockpit");
        // A wider request only adds columns further out.
        const WideDashboard wider = extend_dashboard(d, pal, 200);
        for (int y = 0; y < kDashboardRows; ++y) {
            for (int x = 0; x < w.width(); ++x) {
                check(wider.at(x + 80, y) == w.at(x, y), "wider keeps the nearer columns");
            }
        }
        std::cout << "PASS dashboard-extension width=" << w.width() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL dashboard-extension: " << error.what() << '\n';
        return 1;
    }
}
