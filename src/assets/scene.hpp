// SkyRoads — the render scene, read out of live guest memory.
//
// This is the input to a native renderer: the same facts the original's own
// draw path reads, taken from the same words, with no reinterpretation. It is
// deliberately NOT a reimplementation of gameplay — the guest computes the
// scene, we only observe it, so the native view can never drift from the
// simulation it is drawing.
//
// Every address and scale below is recovered, not assumed:
//
//   ds:0x162C  road table   — base, 14-byte row stride and 2-byte lane stride
//                             all fall out of 1010:04C0's arithmetic
//                             (native/road_cell.hpp), and the live grid is
//                             seven words wide exactly as that predicts.
//   ds:0x9618  track        — 32-bit, 0x10000 per row. 04C0 divides it by
//                             0x2000 then 8 to reach the row, so the low 16
//                             bits are the fraction and bits 13..15 are the
//                             eight TREKDAT sub-row phases.
//   ds:0xAF1C  cross        — 04C0's third argument: (cross/128 - 95) indexed
//                             in units of 46 per lane, bounded at 7*46.
//   ds:0xAF2C  height       — observed resting at 0x2800, the deck height.
//
// The word layout is the documented one and is re-checked at runtime by
// `RoadWord::plausible`: no shipped level may set a bit the layout does not
// define, and the scene dump reports it if one ever does.
#pragma once

#include <cstdint>
#include <vector>

#include "road_cell.hpp"

namespace skyroads {

// DS offsets of the live camera coordinates.
inline constexpr uint16_t kTrackOff = 0x9618;  // 32-bit: lo at 9618, hi at 961A
inline constexpr uint16_t kCrossOff = 0xAF1C;
inline constexpr uint16_t kHeightOff = 0xAF2C;

// Elevation scales (native/road_cell.hpp gives the horizontal ones).
inline constexpr uint16_t kHeightDeck = 0x2800;
inline constexpr uint16_t kHeightHalf = 0x3200;
inline constexpr uint16_t kHeightFull = 0x3C00;
inline constexpr uint16_t kLaneUnit = kCrossPerLane * kCrossUnit; // 0x1700

// The renderer reads rows RELATIVE TO THE CAMERA, exactly as 1010:04C0 does:
// row = track >> 16, lane = (cross/128 - 95)/46, with no bound on the row at
// all. That is deliberate. A first attempt scanned from row 0 for the last
// non-empty row and called that the table extent; the audit then reported the
// scan saturating its own 128-row window while the camera reached row 145, so
// the "extent" was never a fact about the game — only about the window. Using
// the guest's own indexing removes the question.
//
// The compositor window is the current row plus seven (the original's own
// look-ahead); one row behind and a few beyond keep geometry entering and
// leaving continuously rather than popping at the boundary.
inline constexpr int kRowsBehind = 1;
inline constexpr int kRowsAhead = 11;

// One road word. The bit layout is the recovered one; `plausible` is what
// keeps it honest, because a level using an undefined bit would silently
// render as something else.
struct RoadWord {
    uint16_t raw = 0;

    uint8_t deck() const { return raw & 0x0F; }        // 0 = no deck
    uint8_t raised_top() const { return (raw >> 4) & 0x0F; }
    bool passage() const { return raw & 0x0100; }
    bool half() const { return raw & 0x0200; }
    bool full() const { return raw & 0x0400; }
    bool empty() const { return raw == 0; }
    static bool plausible(uint16_t raw) { return (raw & 0xF800) == 0; }
    bool operator==(const RoadWord& o) const { return raw == o.raw; }
    bool operator!=(const RoadWord& o) const { return raw != o.raw; }

    // The structural family the original's 2D1F dispatch distinguishes. The
    // numbering is the dispatch's own selector, so it can be compared against
    // a trace of the guest rather than against a description of it.
    //   0 deck only      1 exposed tube        2 half solid
    //   3 carved half    4 full solid          5 carved full
    int family() const {
        if (full()) return passage() ? 5 : 4;
        if (half()) return passage() ? 3 : 2;
        return passage() ? 1 : 0;
    }
};

struct Camera {
    uint32_t track = 0; // 0x10000 per row
    uint16_t cross = 0; // 46*128 per lane, origin 95*128 left of lane 0
    uint16_t height = 0;

    double row() const { return track / 65536.0; }
    // The eight preprojected TREKDAT phases: 04C0's /0x2000 step is exactly
    // one eighth of a row, which is why the phase is these three bits.
    int phase() const { return static_cast<int>((track >> 13) & 7); }
    // Lane coordinate in lane units, continuous. Lane 0 starts at 0.0.
    double lane() const {
        return (static_cast<double>(cross) - kCrossOrigin * kCrossUnit) /
               kLaneUnit;
    }
    double height_units() const {
        return static_cast<double>(height) / kLaneUnit;
    }
};

// The road cells the camera can see, indexed by ABSOLUTE row so identities
// stay stable as the window slides.
struct Scene {
    std::vector<RoadWord> road; // (last_row - first_row + 1) * kRoadLanes
    int first_row = 0, last_row = -1;
    Camera cam;
    uint8_t palette[256][3] = {};
    bool implausible_word = false; // a word outside the recovered layout
    uint16_t implausible_raw = 0;
    int implausible_row = -1, implausible_lane = -1;

    int rows() const { return last_row - first_row + 1; }

    const RoadWord& at(int row, int lane) const {
        static const RoadWord kEmpty;
        if (row < first_row || row > last_row || lane < 0 || lane >= kRoadLanes)
            return kEmpty;
        return road[static_cast<size_t>(row - first_row) * kRoadLanes + lane];
    }
};

// One road word, addressed exactly as 1010:04C0 addresses it.
template <typename Read16>
inline RoadWord road_word(Read16 rd16, int row, int lane) {
    return RoadWord{rd16(static_cast<uint16_t>(kRoadTableBase +
                                               row * kRoadRowBytes + lane * 2))};
}

// Read the camera, then the rows around it. `rd16(off)` reads a word from the
// game's data segment; the caller supplies it so this header stays free of
// PortForge. `behind`/`ahead` default to the compositor window.
template <typename Read16>
Scene read_scene(Read16 rd16, int behind = kRowsBehind, int ahead = kRowsAhead) {
    Scene s;
    s.cam.track = static_cast<uint32_t>(rd16(kTrackOff)) |
                  (static_cast<uint32_t>(rd16(kTrackOff + 2)) << 16);
    s.cam.cross = rd16(kCrossOff);
    s.cam.height = rd16(kHeightOff);

    const int here = static_cast<int>(s.cam.track >> 16);
    s.first_row = here - behind < 0 ? 0 : here - behind;
    s.last_row = here + ahead;
    s.road.resize(static_cast<size_t>(s.rows()) * kRoadLanes);
    for (int r = s.first_row; r <= s.last_row; ++r)
        for (int l = 0; l < kRoadLanes; ++l) {
            const RoadWord w = road_word(rd16, r, l);
            s.road[static_cast<size_t>(r - s.first_row) * kRoadLanes + l] = w;
            if (w.raw && !RoadWord::plausible(w.raw) && !s.implausible_word) {
                s.implausible_word = true;
                s.implausible_raw = w.raw;
                s.implausible_row = r;
                s.implausible_lane = l;
            }
        }
    return s;
}

} // namespace skyroads
