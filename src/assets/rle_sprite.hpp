// SkyRoads — recovered renderer: the RLE span rasterizer pair.
//
// Original: 1010:3153 (forward) and 1010:3190 (backward mirror). These are the
// dominant in-game render cost — they paint every road tile, one vertical
// strip of horizontal spans per call, from an RLE control stream in the
// current display-list segment.
//
// Stream layout (recovered by dos_re/skyroads_port, [asm 3153-318F / 3190-31D0]):
//
//     byte  index     -> fill colour = DGROUP[0x352 + index*4]  (forward)
//                                      DGROUP[0x353 + index*4]  (backward)
//     word  dest_off  -> starting destination offset (backward: minus one)
//     per row:  byte ctrl     (0xFF terminates the strip)
//               byte runlen
//               byte          (skipped)
//       forward:  di -= ctrl, paint runlen bytes FORWARD from di
//       backward: di += ctrl, paint runlen bytes ending AT di
//       then di = row_anchor + 0x140  (one scanline down)
//
// Pure pixel/stream semantics: no CPU, no registers. Reads and writes go
// through callables so the same code serves the in-place absorption (guest
// memory) and any future standalone carrier.
#pragma once

#include <cstdint>

namespace skyroads {

inline constexpr uint16_t kFillTableForward = 0x0352;
inline constexpr uint16_t kFillTableBackward = 0x0353;
inline constexpr uint16_t kRowStride = 0x0140; // 320 bytes = one scanline
inline constexpr uint8_t kRleTerminator = 0xFF;

// The shape of a strip's control stream — everything its instruction cost
// depends on. `rows` is the number of control records before the terminator;
// `odd_rows` counts those whose run length is odd.
struct StripShape {
    uint32_t rows = 0;
    uint32_t odd_rows = 0;
};

// Walk a strip's control stream without painting.
template <typename ReadByte>
StripShape strip_shape(ReadByte rb, uint16_t list_seg, uint16_t si) {
    StripShape s;
    si = static_cast<uint16_t>(si + 3); // past the index byte and dest word
    for (;;) {
        const uint8_t ctrl = rb(list_seg, si);
        si = static_cast<uint16_t>(si + 1);
        if (ctrl == kRleTerminator) return s;
        const uint8_t runlen = rb(list_seg, si);
        si = static_cast<uint16_t>(si + 2);
        ++s.rows;
        if (runlen & 1) ++s.odd_rows;
    }
}

// One painted horizontal run, in destination-buffer offsets. The destination
// is a 320-byte-per-row buffer (kRowStride is the original's own scanline
// step), so `off % 320` and `off / 320` are screen x and y.
struct StripSpan {
    uint16_t off = 0;  // leftmost painted byte
    uint8_t length = 0;
};

// Walk a strip's control stream and report the runs it WOULD paint, without
// painting. This is the paint loop's addressing with the stores removed — the
// two must stay in step, which is why they sit side by side here.
//
// It exists so a calibration tool can see exactly which pixels the ROAD
// rasterizer owns, without a per-pixel tap in the shipped paint path and
// without having to segment the finished framebuffer by colour.
template <typename ReadByte, typename Sink>
void strip_spans(ReadByte rb, uint16_t list_seg, uint16_t si, bool backward,
                 Sink sink) {
    si = static_cast<uint16_t>(si + 1); // index byte
    uint16_t di = static_cast<uint16_t>(
        rb(list_seg, si) | (rb(list_seg, static_cast<uint16_t>(si + 1)) << 8));
    if (backward) di = static_cast<uint16_t>(di - 1);
    si = static_cast<uint16_t>(si + 2);
    for (;;) {
        const uint8_t ctrl = rb(list_seg, si);
        si = static_cast<uint16_t>(si + 1);
        if (ctrl == kRleTerminator) return;
        const uint16_t anchor = di;
        di = static_cast<uint16_t>(backward ? di + ctrl : di - ctrl);
        const uint8_t runlen = rb(list_seg, si);
        si = static_cast<uint16_t>(si + 2);
        // Forward paints from di rightward; backward paints leftward ENDING at
        // di, so its leftmost byte is di - (runlen - 1).
        if (runlen)
            sink(StripSpan{backward ? static_cast<uint16_t>(di - (runlen - 1))
                                    : di,
                           runlen});
        di = static_cast<uint16_t>(anchor + kRowStride);
    }
}

// The ORIGINAL routine's exact guest-instruction cost for that stream.
//
// MEASURED, not modelled from the disassembly: a probe recorded
// (rows, odd_rows) -> cost for all 28,945 calls of each twin over a replay.
// 236 distinct shapes, ZERO ambiguity — every shape always costs the same —
// and the fit is exactly linear, checked against all 236:
//
//     forward  (3153):  18 + 17*rows + odd_rows
//     backward (3190):  19 + 20*rows + odd_rows
//
// The twins differ: the backward one carries a per-iteration `cld` and its own
// addressing, so its row body is three instructions longer. Assuming one model
// for both is exactly the mistake that showed up as a 1,686-instruction drift.
//
// The +1 per odd run is the trailing `stosb` after `rep stosw` has painted the
// whole words. Pixel COUNT does not appear at all because the interpreter
// counts a REP block as a single instruction.
//
// Charging this exactly is what lets the rasterizers be Faithful rather than
// Platform, and that matters for more than tidiness: in real mode guest-visible
// TIME derives from the instruction count, so a replacement that mischarges it
// is one the GUEST can observe. Excluding timing from the comparison does not
// stop the guest's own logic from diverging on the time it reads.
inline uint64_t strip_cost(const StripShape& s, bool backward) {
    return backward ? 19u + 20u * s.rows + s.odd_rows
                    : 18u + 17u * s.rows + s.odd_rows;
}

// Paint one forward strip. Returns the stream cursor just past the 0xFF.
// `rb(seg, off)` reads a byte; `wb(seg, off, v)` writes one.
template <typename ReadByte, typename WriteByte>
uint16_t rle_sprite_forward(ReadByte rb, WriteByte wb, uint16_t dgroup_seg,
                            uint16_t list_seg, uint16_t dest_seg, uint16_t si) {
    const uint8_t index = rb(list_seg, si);
    si = static_cast<uint16_t>(si + 1);
    const uint8_t fill = rb(
        dgroup_seg, static_cast<uint16_t>(kFillTableForward +
                                          static_cast<uint16_t>(index << 2)));
    uint16_t di = static_cast<uint16_t>(
        rb(list_seg, si) | (rb(list_seg, static_cast<uint16_t>(si + 1)) << 8));
    si = static_cast<uint16_t>(si + 2);
    for (;;) {
        const uint8_t ctrl = rb(list_seg, si);
        si = static_cast<uint16_t>(si + 1);
        if (ctrl == kRleTerminator) return si;
        const uint16_t anchor = di;
        di = static_cast<uint16_t>(di - ctrl);
        const uint8_t runlen = rb(list_seg, si);
        si = static_cast<uint16_t>(si + 2); // runlen byte + one skipped
        for (uint8_t i = 0; i < runlen; ++i) {
            wb(dest_seg, di, fill);
            di = static_cast<uint16_t>(di + 1);
        }
        di = static_cast<uint16_t>(anchor + kRowStride);
    }
}

// Paint one backward (mirrored) strip. Returns the cursor past the 0xFF.
template <typename ReadByte, typename WriteByte>
uint16_t rle_sprite_backward(ReadByte rb, WriteByte wb, uint16_t dgroup_seg,
                             uint16_t list_seg, uint16_t dest_seg, uint16_t si) {
    const uint8_t index = rb(list_seg, si);
    si = static_cast<uint16_t>(si + 1);
    const uint8_t fill = rb(
        dgroup_seg, static_cast<uint16_t>(kFillTableBackward +
                                          static_cast<uint16_t>(index << 2)));
    uint16_t di = static_cast<uint16_t>(
        (rb(list_seg, si) | (rb(list_seg, static_cast<uint16_t>(si + 1)) << 8)) - 1);
    si = static_cast<uint16_t>(si + 2);
    for (;;) {
        const uint8_t ctrl = rb(list_seg, si);
        si = static_cast<uint16_t>(si + 1);
        if (ctrl == kRleTerminator) return si;
        const uint16_t anchor = di;
        di = static_cast<uint16_t>(di + ctrl);
        const uint8_t runlen = rb(list_seg, si);
        si = static_cast<uint16_t>(si + 2);
        uint16_t p = di;
        for (uint8_t i = 0; i < runlen; ++i) {
            wb(dest_seg, p, fill);
            p = static_cast<uint16_t>(p - 1);
        }
        di = static_cast<uint16_t>(anchor + kRowStride);
    }
}

} // namespace skyroads
