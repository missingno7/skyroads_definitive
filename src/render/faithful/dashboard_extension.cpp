#include "dashboard_extension.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <stdexcept>

namespace skyroads {

namespace {

using Rgb = std::array<float, 3>;
constexpr int kBand = 16;        // outer columns read on each side
constexpr int kProbe = 10;       // inward distance used to measure seam slopes
constexpr float kSeamStep = 9.0f;  // colour change (0..63 scale, summed) that marks a seam
constexpr float kSeamEase = 10.0f; // columns over which seams level out
constexpr int kMaxJoints = 8;
constexpr float kPanelStep = 0.93f;   // each panel further out is a shade darker
constexpr float kBevelLight = 1.16f;  // the lit edge of a joint
constexpr float kBevelDark = 0.80f;   // and its shadow

// Where panel joint j crosses row y, in columns outward from the edge. Joints
// lean toward the centre at the bottom like the original's seams; spacing
// varies a little so the panels don't read as a repeating pattern.
float joint_at(int j, int y) {
    const float base = 52.0f + 78.0f * float(j) + float((j * 23) % 17);
    return base - (float(y) - 35.0f) * 0.42f;
}

float distance(const Rgb& a, const Rgb& b) {
    return std::fabs(a[0] - b[0]) + std::fabs(a[1] - b[1]) + std::fabs(a[2] - b[2]);
}

// One side of the dashboard, read with x measured inward from its outer edge.
class Side {
public:
    Side(const IndexedPicture& d, const std::vector<PicturePaletteColor>& pal, bool left)
        : d_(d), pal_(pal), left_(left) {}

    int column(int inward) const { return left_ ? inward : kDashboardWidth - 1 - inward; }
    std::uint8_t local(int inward, int y) const {
        return d_.pixels[std::size_t(y) * kDashboardWidth + std::size_t(column(inward))];
    }
    bool opaque(int inward, int y) const { return local(inward, y) != 0 || y >= 9; }

    // The surface colour at a point with the dither averaged out (2x2).
    // Transparent points have no colour.
    bool colour(int inward, int y, Rgb& out) const {
        if (!opaque(inward, y)) return false;
        Rgb sum{0, 0, 0};
        int n = 0;
        for (int dy = 0; dy < 2; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                const int yy = std::min(kDashboardRows - 1, y + dy);
                const int xx = inward + dx;
                if (!opaque(xx, yy)) continue;
                const auto& c = pal_[local(xx, yy)];
                sum[0] += c.red;
                sum[1] += c.green;
                sum[2] += c.blue;
                ++n;
            }
        }
        for (auto& v : sum) v /= float(std::max(1, n));
        out = sum;
        return true;
    }

private:
    const IndexedPicture& d_;
    const std::vector<PicturePaletteColor>& pal_;
    bool left_;
};

// A run of rows at the edge with one surface (or the sky), and the seam
// below it continued outward along its slope.
struct Facet {
    int top = 0;            // first row at the edge
    bool sky = false;
    Rgb colour{0, 0, 0};
    Rgb trend{0, 0, 0};     // change per column going outward (damped)
    float seam_row = 0;     // the seam under this facet, at the edge
    float seam_slope = 0;   // rows per column going outward
};

// Reads the facets met at one edge.
std::vector<Facet> read_edge(const Side& side) {
    // Edge profile: averaged colours of the outer two columns.
    struct Row {
        bool sky;
        Rgb c;
    };
    auto profile = [&](int inward) {
        std::vector<Row> rows(kDashboardRows);
        for (int y = 0; y < kDashboardRows; ++y) {
            Rgb c{0, 0, 0};
            rows[std::size_t(y)].sky = !side.colour(inward, y, c);
            rows[std::size_t(y)].c = c;
        }
        return rows;
    };
    const auto edge = profile(0);
    auto differs = [](const Row& a, const Row& b) {
        return a.sky != b.sky || (!a.sky && distance(a.c, b.c) > kSeamStep);
    };
    // Seams at the edge: rows where the surface changes.
    std::vector<int> seams;
    for (int y = 1; y < kDashboardRows; ++y) {
        if (differs(edge[std::size_t(y - 1)], edge[std::size_t(y)])) seams.push_back(y);
    }
    // Facets between seams.
    std::vector<Facet> facets;
    int start = 0;
    for (std::size_t k = 0; k <= seams.size(); ++k) {
        const int end = k < seams.size() ? seams[k] : kDashboardRows;
        Facet f;
        f.top = start;
        f.sky = edge[std::size_t(start)].sky;
        if (!f.sky) {
            Rgb sum{0, 0, 0}, inner{0, 0, 0};
            int n = 0, m = 0;
            for (int y = start; y < end; ++y) {
                Rgb c;
                if (side.colour(0, y, c)) {
                    for (int i = 0; i < 3; ++i) sum[std::size_t(i)] += c[std::size_t(i)];
                    ++n;
                }
                if (side.colour(kProbe, y, c)) {
                    for (int i = 0; i < 3; ++i) inner[std::size_t(i)] += c[std::size_t(i)];
                    ++m;
                }
            }
            for (int i = 0; i < 3; ++i) {
                f.colour[std::size_t(i)] = sum[std::size_t(i)] / float(std::max(1, n));
                const float in = m ? inner[std::size_t(i)] / float(m) : f.colour[std::size_t(i)];
                // Shading keeps its direction a little way outward.
                f.trend[std::size_t(i)] = std::clamp((f.colour[std::size_t(i)] - in) / float(kProbe), -0.25f, 0.25f);
            }
        }
        f.seam_row = float(end);
        facets.push_back(f);
        start = end;
    }
    // Seam slopes: find each seam again kProbe columns inward.
    for (std::size_t k = 0; k + 1 < facets.size(); ++k) {
        const int row = int(facets[k].seam_row);
        const auto inner = profile(kProbe);
        int best = -1, best_dist = 99;
        for (int y = std::max(1, row - 12); y <= std::min(kDashboardRows - 1, row + 12); ++y) {
            if (!differs(inner[std::size_t(y - 1)], inner[std::size_t(y)])) continue;
            // The same seam separates similar surfaces on both sides.
            const bool same_upper = inner[std::size_t(y - 1)].sky == facets[k].sky &&
                                    (facets[k].sky || distance(inner[std::size_t(y - 1)].c, facets[k].colour) < 2 * kSeamStep);
            if (!same_upper) continue;
            if (std::abs(y - row) < best_dist) {
                best_dist = std::abs(y - row);
                best = y;
            }
        }
        // Inward the seam is at `best`; outward it keeps going the other way.
        const float slope = best < 0 ? 0.0f : float(row - best) / float(kProbe);
        facets[k].seam_slope = std::clamp(slope, -1.5f, 1.5f);
    }
    return facets;
}

// Picks how to draw a colour: a solid colour or a 50% checkerboard of two,
// from the colours the dashboard's surfaces use.
struct Shade {
    std::uint8_t a = 0, b = 0;  // equal: solid
};

class Shader {
public:
    Shader(const std::vector<PicturePaletteColor>& pal, const std::set<std::uint8_t>& colours) {
        for (auto i : colours) {
            if (i == 0) continue;
            const auto& c = pal[i];
            list_.push_back({i, Rgb{float(c.red), float(c.green), float(c.blue)}});
        }
    }
    Shade shade(const Rgb& want) const {
        Shade best;
        float best_err = 1e9f;
        for (std::size_t i = 0; i < list_.size(); ++i) {
            for (std::size_t j = i; j < list_.size(); ++j) {
                const Rgb& p = list_[i].second;
                const Rgb& q = list_[j].second;
                // Only neighbouring shades dither together, as in the original.
                if (j != i && distance(p, q) > 12.0f) continue;
                const Rgb mix{(p[0] + q[0]) / 2, (p[1] + q[1]) / 2, (p[2] + q[2]) / 2};
                const float err = distance(mix, want) + (j != i ? 0.4f : 0.0f);
                if (err < best_err) {
                    best_err = err;
                    best = {list_[i].first, list_[j].first};
                }
            }
        }
        return best;
    }

private:
    std::vector<std::pair<std::uint8_t, Rgb>> list_;
};

} // namespace

WideDashboard extend_dashboard(const IndexedPicture& dashboard, const std::vector<PicturePaletteColor>& palette,
                               int extension) {
    if (dashboard.lines != kDashboardRows || dashboard.line_length != kDashboardWidth ||
        dashboard.pixels.size() != std::size_t(kDashboardRows) * kDashboardWidth) {
        throw std::invalid_argument("dashboard picture geometry differs");
    }
    WideDashboard out;
    out.extension = std::max(0, extension);
    const int width = out.width();
    out.pixels.assign(std::size_t(width) * kDashboardRows, 0);
    // The original, untouched.
    for (int y = 0; y < kDashboardRows; ++y) {
        std::copy_n(&dashboard.pixels[std::size_t(y) * kDashboardWidth], kDashboardWidth,
                    &out.pixels[std::size_t(y) * std::size_t(width) + std::size_t(out.extension)]);
    }
    for (const bool left : {true, false}) {
        const Side side(dashboard, palette, left);
        const std::vector<Facet> facets = read_edge(side);
        // The colours the outer surfaces are drawn with.
        std::set<std::uint8_t> colours;
        for (int x = 0; x < kBand; ++x) {
            for (int y = 0; y < kDashboardRows; ++y) {
                if (side.local(x, y) != 0) colours.insert(side.local(x, y));
            }
        }
        const Shader shader(palette, colours);
        for (int d = 1; d <= out.extension; ++d) {
            // Global column, for the checkerboard phase.
            const int x = left ? out.extension - d : out.extension + kDashboardWidth - 1 + d;
            // Where each seam is at this distance; a point lies in the facet
            // whose seams enclose it (seams that cross keep their order).
            // Seams keep their slope at the edge and ease to horizontal
            // outward, as the cockpit wall curves round toward the player;
            // every facet met at the edge carries on as a panel.
            std::vector<float> rows;
            rows.reserve(facets.size());
            const float run = kSeamEase * (1.0f - std::exp(-float(d) / kSeamEase));
            for (const Facet& f : facets) rows.push_back(f.seam_row + f.seam_slope * run);
            for (int y = 0; y < kDashboardRows; ++y) {
                std::size_t k = 0;
                while (k + 1 < facets.size() && float(y) >= rows[k]) ++k;
                const Facet& f = facets[k];
                std::uint8_t value = 0;
                if (!f.sky || y >= 9) {
                    const Facet* surface = &f;
                    // Below the open top rows the cockpit is solid: a sky
                    // facet there takes the nearest surface below it.
                    for (std::size_t j = k; surface->sky && j < facets.size(); ++j) surface = &facets[j];
                    const float fade = 12.0f * (1.0f - std::exp(-float(d) / 12.0f));
                    Rgb c = surface->colour;
                    for (int i = 0; i < 3; ++i) {
                        c[std::size_t(i)] = std::clamp(c[std::size_t(i)] + surface->trend[std::size_t(i)] * fade, 0.0f, 63.0f);
                    }
                    // Panel joints: the wall is built of angled panels like
                    // the original's, each one shade darker as it turns away
                    // from the light, with a one-pixel bevel at each joint.
                    float gain = 1.0f;
                    for (int j = 0; j < kMaxJoints; ++j) {
                        const float joint = joint_at(j, y);
                        if (float(d) < joint) break;
                        const float into = float(d) - joint;
                        if (into < 1.0f) gain *= kBevelLight;
                        else if (into < 2.0f) gain *= kBevelDark;
                        else gain *= kPanelStep;
                    }
                    for (auto& v : c) v = std::clamp(v * gain, 0.0f, 63.0f);
                    const Shade s = shader.shade(c);
                    value = ((x + y) & 1) ? s.b : s.a;
                }
                out.pixels[std::size_t(y) * std::size_t(width) + std::size_t(x)] = value;
            }
        }
    }
    return out;
}

} // namespace skyroads
