#include "dashboard_extension.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <stdexcept>

namespace skyroads {

namespace {

using Rgb = std::array<float, 3>;
constexpr int kBand = 16;          // outer columns whose colours the sides may use
constexpr float kSeamStep = 6.0f;  // colour change (0..63 scale, summed) that marks a seam
// Inward distances at which a seam is looked for again to measure its slope
// (the original's seams are long straight lines).
constexpr std::array<int, 4> kProbes{{6, 12, 20, 28}};
constexpr int kMaxJoints = 10;
constexpr float kBevelLight = 1.10f;  // the lit edge of a joint
constexpr float kBevelDark = 0.86f;   // and its shadow

float distance(const Rgb& a, const Rgb& b) {
    return std::fabs(a[0] - b[0]) + std::fabs(a[1] - b[1]) + std::fabs(a[2] - b[2]);
}

float luminance(const Rgb& c) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; }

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

    // The surface colour at a point with the dither averaged out. The
    // dither is a checkerboard, so averaging along the row removes it while
    // keeping every step between rows sharp (seams are found row by row).
    // Transparent points have no colour.
    bool colour(int inward, int y, Rgb& out) const {
        if (!opaque(inward, y)) return false;
        Rgb sum{0, 0, 0};
        int n = 0;
        for (int dx = 0; dx < 2; ++dx) {
            const int xx = inward + dx;
            if (!opaque(xx, y)) continue;
            const auto& c = pal_[local(xx, y)];
            sum[0] += c.red;
            sum[1] += c.green;
            sum[2] += c.blue;
            ++n;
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

// A plane met at the edge (or the open sky above the rim), with the seam
// below it continued outward as a straight line.
struct Facet {
    int top = 0;            // first row at the edge
    int bottom = 0;         // last row at the edge
    bool sky = false;
    Rgb colour{0, 0, 0};    // at the edge, at the plane's middle row
    Rgb vertical{0, 0, 0};  // change per row (the plane's gradient)
    Rgb trend{0, 0, 0};     // change per column going outward
    float seam_row = 0;     // the seam under this plane, at the edge
    float seam_slope = 0;   // rows per column going outward
    float mid() const { return 0.5f * float(top + bottom); }
};

struct EdgeReading {
    std::vector<Facet> facets;
    float diagonal = -1.2f;  // the slope of the edge's diagonal seams (rows per column outward)
    float contrast = 0.9f;   // darker / lighter plane across its strongest seam
};

struct Row {
    bool sky = false;
    Rgb c{0, 0, 0};
};

std::vector<Row> profile(const Side& side, int inward) {
    std::vector<Row> rows(kDashboardRows);
    for (int y = 0; y < kDashboardRows; ++y) {
        Rgb c{0, 0, 0};
        rows[std::size_t(y)].sky = !side.colour(inward, y, c);
        rows[std::size_t(y)].c = c;
    }
    return rows;
}

bool differs(const Row& a, const Row& b) {
    return a.sky != b.sky || (!a.sky && distance(a.c, b.c) > kSeamStep);
}

// Reads the planes met at one edge, their gradients and the seams between
// them with their slopes.
EdgeReading read_edge(const Side& side) {
    EdgeReading reading;
    const auto edge = profile(side, 0);
    // Seams: rows where the surface changes. A slanted seam spreads its step
    // over a couple of rows; only the strongest row of each step counts.
    auto step = [&](int y) {
        const Row& a = edge[std::size_t(y - 1)];
        const Row& b = edge[std::size_t(y)];
        if (a.sky != b.sky) return 1000.0f;
        return a.sky ? 0.0f : distance(a.c, b.c);
    };
    std::vector<int> seams;
    for (int y = 1; y < kDashboardRows; ++y) {
        const float here = step(y);
        if (here <= kSeamStep) continue;
        const float before = y > 1 ? step(y - 1) : 0.0f;
        const float after = y + 1 < kDashboardRows ? step(y + 1) : 0.0f;
        if (here < before || here < after) continue;
        if (!seams.empty() && y - seams.back() < 2) continue;
        seams.push_back(y);
    }
    std::vector<Facet>& facets = reading.facets;
    int start = 0;
    for (std::size_t k = 0; k <= seams.size(); ++k) {
        const int end = k < seams.size() ? seams[k] : kDashboardRows;
        Facet f;
        f.top = start;
        f.bottom = end - 1;
        f.sky = edge[std::size_t(start)].sky;
        if (!f.sky) {
            // Least-squares gradient over the plane's rows at the edge, and
            // its trend a few columns in.
            float sy = 0, syy = 0, n = 0;
            Rgb sc{0, 0, 0}, syc{0, 0, 0}, inner{0, 0, 0};
            int m = 0;
            for (int y = start; y < end; ++y) {
                Rgb c;
                if (!side.colour(0, y, c)) continue;
                const float t = float(y);
                sy += t;
                syy += t * t;
                n += 1;
                for (std::size_t i = 0; i < 3; ++i) {
                    sc[i] += c[i];
                    syc[i] += t * c[i];
                }
                if (side.colour(8, y, c)) {
                    for (std::size_t i = 0; i < 3; ++i) inner[i] += c[i];
                    ++m;
                }
            }
            const float mean_y = n > 0 ? sy / n : f.mid();
            const float var = n > 0 ? syy / n - mean_y * mean_y : 0.0f;
            for (std::size_t i = 0; i < 3; ++i) {
                const float mean_c = n > 0 ? sc[i] / n : 0.0f;
                const float slope = var > 0.5f ? (syc[i] / n - mean_y * mean_c) / var : 0.0f;
                f.vertical[i] = std::clamp(slope, -0.6f, 0.6f);
                f.colour[i] = mean_c + f.vertical[i] * (f.mid() - mean_y);
                const float in = m ? inner[i] / float(m) : mean_c;
                f.trend[i] = std::clamp((mean_c - in) / 8.0f, -0.15f, 0.15f);
            }
        }
        f.seam_row = float(end);
        facets.push_back(f);
        start = end;
    }

    // Slopes: each seam found again at several inward distances, fitted
    // as a straight line.
    std::vector<std::vector<Row>> inner;
    for (const int p : kProbes) inner.push_back(profile(side, p));
    std::vector<float> diagonals;
    float best_step = 0;
    for (std::size_t k = 0; k + 1 < facets.size(); ++k) {
        float row = facets[k].seam_row;
        std::vector<std::pair<float, float>> points{{0.0f, row}};
        for (std::size_t p = 0; p < kProbes.size(); ++p) {
            // Follow the seam from where it was last seen.
            const float expect = points.size() >= 2
                ? points.back().second + (points.back().second - points[points.size() - 2].second) /
                      std::max(1.0f, points.back().first - points[points.size() - 2].first) *
                      (float(kProbes[p]) - points.back().first)
                : row;
            int best = -1, best_dist = 99;
            for (int y = std::max(1, int(expect) - 10); y <= std::min(kDashboardRows - 1, int(expect) + 10); ++y) {
                const auto& col = inner[p];
                if (!differs(col[std::size_t(y - 1)], col[std::size_t(y)])) continue;
                const bool same_upper = col[std::size_t(y - 1)].sky == facets[k].sky &&
                                        (facets[k].sky || distance(col[std::size_t(y - 1)].c, facets[k].colour) <
                                                              2.5f * kSeamStep);
                if (!same_upper) continue;
                const int dist = std::abs(y - int(std::lround(expect)));
                if (dist < best_dist) {
                    best_dist = dist;
                    best = y;
                }
            }
            if (best < 0) break;
            points.push_back({float(kProbes[p]), float(best)});
        }
        float slope = 0.0f;
        if (points.size() >= 2) {
            float mx = 0, my = 0;
            for (const auto& pt : points) {
                mx += pt.first;
                my += pt.second;
            }
            mx /= float(points.size());
            my /= float(points.size());
            float sxx = 0, sxy = 0;
            for (const auto& pt : points) {
                sxx += (pt.first - mx) * (pt.first - mx);
                sxy += (pt.first - mx) * (pt.second - my);
            }
            // Inward slope; outward the line keeps going the other way.
            slope = sxx > 0 ? -(sxy / sxx) : 0.0f;
        }
        facets[k].seam_slope = std::clamp(slope, -2.5f, 2.5f);
        const Facet& upper = facets[k];
        const Facet& lower = facets[k + 1];
        if (!upper.sky && !lower.sky) {
            if (std::fabs(slope) >= 0.4f) diagonals.push_back(slope);
            // The strongest seam between two planes sets the light/dark
            // contrast the extension's panels alternate with.
            const float a = luminance(upper.colour), b = luminance(lower.colour);
            const float step = std::fabs(a - b);
            if (step > best_step && std::max(a, b) > 0.0f) {
                best_step = step;
                reading.contrast = std::clamp(std::min(a, b) / std::max(a, b), 0.78f, 0.95f);
            }
        }
    }
    if (!diagonals.empty()) {
        // The folds lean the same way as the edge's seams, but are panel
        // edges: at least as steep as the original's long diagonals.
        std::sort(diagonals.begin(), diagonals.end());
        const float measured = diagonals[diagonals.size() / 2];
        reading.diagonal = std::copysign(std::max(1.3f, std::fabs(measured) * 2.5f), measured);
    }
    return reading;
}

// Picks how to draw a colour: a solid colour or a 50% checkerboard of two
// neighbouring shades, from the colours the dashboard's outer surfaces use.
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

// Where panel joint j crosses row y, in columns outward from the edge. The
// joints are seams of the original's own diagonal slope; spacing varies a
// little so the panels don't read as a stamped pattern.
float joint_at(int j, int y, float slope) {
    const float run = std::fabs(slope) < 0.3f ? 0.0f : 1.0f / slope;  // columns per row
    const float base = 44.0f + 72.0f * float(j) + float((j * 23) % 19);
    return base + (float(y) - 35.0f) * run;
}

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
        const EdgeReading reading = read_edge(side);
        const std::vector<Facet>& facets = reading.facets;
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
            // The seams carry on as straight lines and fold at each panel
            // joint (the wall turns there, so a seam bends back): a point
            // lies in the plane whose seams enclose it.
            float run = 0.0f;
            {
                float last = 0.0f;
                float direction = 1.0f;
                for (int j = 0; j < kMaxJoints; ++j) {
                    const float joint = joint_at(j, 35, reading.diagonal);
                    if (float(d) <= joint) break;
                    run += direction * (joint - last);
                    last = joint;
                    direction = -direction;
                }
                run += direction * (float(d) - last);
            }
            // The rim against the open sky doesn't fold: it eases to a clean
            // line like the original's top edge.
            const float rim_run = 10.0f * (1.0f - std::exp(-float(d) / 10.0f));
            std::vector<float> rows;
            rows.reserve(facets.size());
            float rim_row = 9.0f;
            for (std::size_t k = 0; k < facets.size(); ++k) {
                const bool rim = facets[k].sky || (k + 1 < facets.size() && facets[k + 1].sky);
                float row = facets[k].seam_row + facets[k].seam_slope * (rim ? rim_run : run);
                if (rim) {
                    rim_row = std::max(rim_row, row);
                } else {
                    // A seam reaching the top edge or the bottom folds back,
                    // so the planes between seams keep alternating outward
                    // instead of being squeezed out.
                    const float lo = rim_row + 1.0f;
                    const float hi = float(kDashboardRows - 1);
                    const float span = hi - lo;
                    if (span > 1.0f) {
                        float u = std::fmod(row - lo, 2.0f * span);
                        if (u < 0.0f) u += 2.0f * span;
                        row = lo + (u <= span ? u : 2.0f * span - u);
                    }
                }
                rows.push_back(row);
            }
            // Folding can reorder seams; keep them in order down the column
            // (the last entry is the bottom of the picture, not a seam). The
            // planes keep their top-to-bottom order between them.
            if (rows.size() > 2) std::sort(rows.begin(), rows.end() - 1);
            for (int y = 0; y < kDashboardRows; ++y) {
                std::size_t k = 0;
                while (k + 1 < facets.size() && float(y) >= rows[k]) ++k;
                const Facet* surface = &facets[k];
                // Below the open top rows the cockpit is solid: the sky there
                // takes the nearest plane below it.
                if (surface->sky && y < 9) continue;  // stays open (index 0)
                for (std::size_t j = k; surface->sky && j < facets.size(); ++j) surface = &facets[j];
                if (surface->sky) {
                    for (std::size_t j = k; surface->sky && j > 0; --j) surface = &facets[j - 1];
                }
                if (surface->sky) continue;
                // The plane's own gradient, kept within the range it shows at
                // the edge, and its outward trend, levelling off.
                const float t = std::clamp(float(y), float(surface->top) - 6.0f, float(surface->bottom) + 6.0f) -
                                surface->mid();
                const float fade = 10.0f * (1.0f - std::exp(-float(d) / 10.0f));
                Rgb c{0, 0, 0};
                for (std::size_t i = 0; i < 3; ++i) {
                    c[i] = surface->colour[i] + surface->vertical[i] * t + surface->trend[i] * fade;
                }
                // Panels: beyond each joint the wall turns, alternating light
                // and dark with the original's own contrast, with a one-pixel
                // bevel along the joint.
                float gain = 1.0f;
                int panels = 0;
                for (int j = 0; j < kMaxJoints; ++j) {
                    const float joint = joint_at(j, y, reading.diagonal);
                    if (float(d) < joint) break;
                    const float into = float(d) - joint;
                    ++panels;
                    if (into < 1.0f) gain = kBevelLight;
                    else if (into < 2.0f) gain = kBevelDark;
                    else gain = (panels % 2) ? reading.contrast : 1.0f;
                }
                for (auto& v : c) v = std::clamp(v * gain * std::pow(0.985f, float(panels)), 0.0f, 63.0f);
                const Shade s = shader.shade(c);
                out.pixels[std::size_t(y) * std::size_t(width) + std::size_t(x)] = ((x + y) & 1) ? s.b : s.a;
            }
        }
    }
    return out;
}

} // namespace skyroads
