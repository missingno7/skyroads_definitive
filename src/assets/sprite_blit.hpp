// SkyRoads — recovered renderer: the masked sprite blit.
//
// Original: 1010:3A22 — the ship's masked flip onto the frame. Copies from the
// source segment to the destination at the SAME offset (the destination cursor
// resets to the source cursor at the top of every row), gated by a packed mask
// where a byte of 2 means opaque. Width is a fixed 29 columns.
//
// Recovered by dos_re/skyroads_port (skyroads/handrecovered/present.py). Reads
// and writes happen exactly where and in the order the original does them —
// one column's mask read, source read and destination write all precede the
// next column's mask read — so an adapter reproducing the memory trace can
// pass its accessors straight through.
#pragma once

#include <cstdint>

namespace skyroads {

inline constexpr uint16_t kSpriteBlitWidth = 29;
// 3A37 `add si,0123h`: 0x1D + 0x123 == 0x140, so the source advances by one
// full 320-byte SCREEN row, not by the sprite's own width. (Read from the
// lifted instruction, after guessing 3 here cost a round of verification.)
inline constexpr uint16_t kSpriteBlitRowSkip = 0x0123;
inline constexpr uint8_t kSpriteMaskOpaque = 0x02;

// Where the three cursors ended up, and what the copy left behind. All of it
// is state the pure blit would discard and the original does not: SI, DI and
// BX are live at `ret` (3A22 pushes nothing and its caller reloads them), so
// they are outputs rather than scratch.
struct SpriteBlitResult {
    uint16_t si = 0, di = 0, bx = 0;
    uint32_t hits = 0;      // opaque columns — the only variable in the cost
    bool wrote = false;     // did any opaque column copy a byte?
    uint8_t last_value = 0; // the last byte an opaque column copied
};

// `rows` is the caller's DX; the original is a do-while, so DX=0 means 0x10000.
template <typename ReadByte, typename WriteByte>
SpriteBlitResult sprite_blit(ReadByte rb, WriteByte wb, uint16_t dest_seg,
                             uint16_t src_seg, uint16_t mask_seg,
                             uint16_t src_off, uint16_t mask_off,
                             uint32_t rows) {
    SpriteBlitResult r;
    uint16_t si = src_off, bx = mask_off, di = src_off;
    for (uint32_t row = 0; row < rows; ++row) {
        di = si; // 3A22 mov di,si
        for (uint16_t col = 0; col < kSpriteBlitWidth; ++col) {
            if (rb(mask_seg, bx) == kSpriteMaskOpaque) { // 3A27 cmp ss:[bx],2
                const uint8_t v = rb(src_seg, si);       // 3A2D mov al,[si]
                wb(dest_seg, di, v);                     // 3A30 mov es:[di],al
                r.last_value = v;
                r.wrote = true;
                ++r.hits;
            }
            si = static_cast<uint16_t>(si + 1);
            di = static_cast<uint16_t>(di + 1);
            bx = static_cast<uint16_t>(bx + 1);
        }
        si = static_cast<uint16_t>(si + kSpriteBlitRowSkip); // 3A38
    }
    r.si = si;
    r.di = di;
    r.bx = bx;
    return r;
}

} // namespace skyroads
