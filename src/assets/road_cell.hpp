// SkyRoads — the road-cell lookup: world coordinates -> road table word.
//
// Original: 1010:04C0, "the keystone every render path calls" — 89,037
// invocations across the replay corpus, from eight call sites (the hottest,
// 1010:174A and 1010:175F, at ~42k each).
//
// It was first absorbed under the name `perspective_transform`, inherited from
// skyroads_port's renderer.py. That name is wrong, and the arithmetic says so:
// there is no projection here at all. The routine converts a 32-bit TRACK
// coordinate and a CROSS-ROAD coordinate into the ds-relative address of one
// cell of the level's road table, and the caller reads that word (1010:0521).
//
// Every constant falls out as a coordinate scale, which is what makes the
// reading certain rather than plausible:
//
//   x / 0x10000            one road ROW per 0x10000  (the two divides, /0x2000
//                          then /8, are the ASM's own form of >>16)
//   * 14                   14 bytes per row = seven uint16 lanes
//   cross / 128 - 95       cross-road units of 128; the origin sits 95 of them
//                          left of lane 0
//   idx / 46 * 2           46 units per LANE, 2 bytes per lane word
//   idx >= 0x142 -> exit   322 = 7 * 46, i.e. exactly one lane past the road
//
// So the lane unit is 46*128 = 0x1700 and the table is a plain row-major
// 7-wide uint16 grid at ds:0x162C — all four facts recovered here rather than
// assumed, and each independently confirmed by the live probe (tools/
// sky_probe.cpp): a level's grid is 7 words wide, the ship's resting cross
// coordinate 0x8000 lands mid-lane-3 (idx 161, remainder 23 of 46), and the
// vertical coordinate rests at the deck height 0x2800.
//
// This file is pure arithmetic — it knows nothing about the CPU, guest memory,
// or PortForge. skyroads_hooks.hpp adapts registers to it and reproduces the
// original's exact exit state. Every step below is a transcription of the
// disassembly, with the original addresses in comments. Nothing is inferred:
// the two divides, the multiply, and the final add are the ASM's own
// operations in its own order, because the caller sees their remainders and
// flags.
#pragma once

#include <cstdint>

namespace skyroads {

// ds-relative base of the level's road table, read at 1010:0521.
inline constexpr uint16_t kRoadTableBase = 0x162C;
inline constexpr uint16_t kRoadLanes = 7;
inline constexpr uint16_t kRoadRowBytes = 14;   // kRoadLanes * sizeof(uint16)
inline constexpr uint16_t kCrossPerLane = 46;   // cross units per lane
inline constexpr uint16_t kCrossUnit = 128;     // cross coordinate units
inline constexpr uint16_t kCrossOrigin = 95;    // units left of lane 0
// The `cmp si,0x142` bound: one lane past the last, i.e. kRoadLanes*kCrossPerLane.
inline constexpr uint16_t kCrossIndexLimit = kRoadLanes * kCrossPerLane;

// Everything a caller — and the exact-state hook — needs from 04C0.
struct RoadCellResult {
    bool in_range = false; // false reproduces the ASM's early `mov ax,0` exit
    uint16_t idx = 0;      // cross index in lane units-of-46 (vs 0x142)
    uint16_t rem128 = 0;   // DX on the out-of-range exit (cross % 128)
    uint16_t offset = 0;   // ds offset of the road word the caller reads
    uint16_t rem46 = 0;    // DX on the in-range exit — position WITHIN the lane
    uint16_t add_lhs = 0;  // operands of the final `add cx,ax` at 051D, whose
    uint16_t add_rhs = 0;  // result is the offset AND sets the exit flags
};

// `track_lo`/`track_hi` are the 32-bit forward coordinate (0x10000 per row);
// `cross` is the cross-road coordinate.
inline RoadCellResult road_cell_offset(uint16_t track_lo, uint16_t track_hi,
                                       uint16_t cross) {
    RoadCellResult r;
    // 04C9: divisor 128 into CX; 04D0: unsigned divide, quotient + remainder.
    r.idx = static_cast<uint16_t>((cross / kCrossUnit) - kCrossOrigin);
    r.rem128 = static_cast<uint16_t>(cross % kCrossUnit);
    // 04D7: `cmp si,0x142` / `jb` — unsigned, so an index left of lane 0 wraps
    // high and is rejected by the same compare.
    if (r.idx >= kCrossIndexLimit) return r; // in_range stays false
    r.in_range = true;

    const uint32_t track = (static_cast<uint32_t>(track_hi) << 16) | track_lo;
    // 04F0 divide by 0x2000, 04FD divide by 8 (together: the road ROW), then
    // 050A MULTIPLIES by 14 (a call to ulong_mul at 5D4C — not a third divide).
    // Only the low word of the product reaches the `add cx,ax`.
    const uint16_t q =
        static_cast<uint16_t>(((track / 0x2000u) / 8u) * kRoadRowBytes);
    r.add_lhs = static_cast<uint16_t>(kRoadTableBase + q);
    // 0519 `div bx` (46) then 051B `shl ax,1`: the lane, as a word offset.
    r.add_rhs = static_cast<uint16_t>(2u * (r.idx / kCrossPerLane));
    r.offset = static_cast<uint16_t>(r.add_lhs + r.add_rhs);
    r.rem46 = static_cast<uint16_t>(r.idx % kCrossPerLane);
    return r;
}

} // namespace skyroads
