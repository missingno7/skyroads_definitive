// SkyRoads — the road-cell decoration dispatcher (1010:364F).
//
// One of the two routines the per-cell setup at 1010:3582 installs in the
// indirect slot DGROUP:0x0E42 and then calls once per road cell (1010:35F8).
// It is a pure decision tree: it reads six words describing the current cell
// and two of its neighbours, and for each pattern that matches it loads a
// 16-bit SHAPE ID into AX and calls the shared sprite blitter at 1010:38BF.
// At most seven shapes are emitted; nothing else happens. No prologue, no
// saved registers, no stack frame, no loop, no self-modifying code, no writes
// of its own, one exit at the near `ret` at 1010:36F2.
//
// The sibling 0x36F3 is the detailed variant (22 call sites); this is the
// simple one (12 sites). Which is installed is chosen by 1010:34BD / 34D7.
//
// This is the first routine absorbed here WITHOUT absorbing what it calls: the
// decision becomes native and 38BF keeps running as guest code, through
// runtime::call_guest_near. Only the constants live in this header — the tree
// itself is in skyroads_hooks.hpp, because each of its `cmp`s must go through
// the interpreter's own ALU in the original's order relative to the calls, and
// splitting that across two files would let the two drift.
//
// THE TREE (each line is one `cmp`/`jcc` pair = 2 guest instructions; the
// lifter charges the jcc once whether or not it is taken, so there is no
// taken/not-taken asymmetry anywhere):
//
//   364F  V56 != 0            -> group 2          | spine
//   3656    V58 == 0          -> group 2
//   365D    C50 == 1          -> emit 0000 @366A
//   366A    V5A == 0          -> emit 0001 @3677
//   3677  C4E >= 3 (unsigned) -> group 3          | spine
//   367E    C50 == 3          -> emit 0200 @368B
//   368B    C50 <  3          -> group 3
//   3692    C52 <  3          -> emit 0201 @369F
//   369F  C4E != 1            -> group 4          | spine
//   36A6    C50 == 2          -> emit 0400..0405 @36B3,36B9,36BF,36C5,36CB,36D1
//   36D1  C4E >= 4 (unsigned) -> ret              | spine
//   36D8    C50 == 4          -> emit 0500 @36E5
//   36E5    C52 <  4          -> emit 0501 @36F2
//   36F2  ret                                     | spine
//
// Own cost = 9 (the five spine blocks) + 2 per line above that executes.
// Minimum 9 with no calls; maximum 37 with seven calls.
#pragma once

#include <cstdint>

namespace skyroads {

// DGROUP words the dispatcher reads, all filled in by 1010:3582 before the
// indirect call. C4E is this cell's kind, C50 the next cell's, C52 the one
// after that.
inline constexpr uint16_t kDecorC4E = 0x0E4E;
inline constexpr uint16_t kDecorC50 = 0x0E50;
inline constexpr uint16_t kDecorC52 = 0x0E52;
inline constexpr uint16_t kDecorV56 = 0x0E56;
inline constexpr uint16_t kDecorV58 = 0x0E58;
inline constexpr uint16_t kDecorV5A = 0x0E5A;

inline constexpr uint16_t kSpriteBlitter = 0x38BF;

// The spine: 364F, 3677, 369F, 36D1 (two each) and the ret at 36F2.
inline constexpr uint64_t kDecorSpineCost = 9;

// The six consecutive `mov ax,imm16 / call` blocks at 36AD..36CB, with the
// address each one's `call` pushes — the instruction after it, six bytes on.
struct DecorationCall {
    uint16_t shape;
    uint16_t return_ip;
};
inline constexpr DecorationCall kDecorBurst[6] = {
    {0x0400, 0x36B3}, {0x0401, 0x36B9}, {0x0402, 0x36BF},
    {0x0403, 0x36C5}, {0x0404, 0x36CB}, {0x0405, 0x36D1},
};

} // namespace skyroads
