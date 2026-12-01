// SkyRoads — the compiler's 32-bit arithmetic helpers.
//
// These are not game logic: they are Microsoft C runtime routines the game was
// linked against, and they are among the hottest code in the program precisely
// because SkyRoads does its world arithmetic in 32-bit fixed point. Over the
// recorded corpus 1010:5D4C alone is entered 721,711 times — more often than
// every renderer entry point except the road-cell lookup and the rasterizers.
//
// Recovered by reading the lifted instruction stream block by block
// (artifacts/generated), which is the disassembly in a form that also states
// the exact cost: one `++m.guest_instructions` per instruction.
#pragma once

#include <cstdint>

namespace skyroads {

// 1010:5D4C — 32x32 -> 32 unsigned multiply, callee-cleanup (`ret 8`).
//
//   5D4C push bp / mov bp,sp
//   5D4F mov ax,[bp+6]     a_hi
//   5D52 mov bx,[bp+0A]    b_hi
//   5D55 or  bx,ax         -> NZ iff EITHER high word is non-zero
//   5D57 mov bx,[bp+8]     b_lo   (before the branch: BX is b_lo on both paths)
//   5D5A jnz 5D67
//   simple:  mov ax,[bp+4] / mul bx / mov sp,bp / pop bp / ret 8
//   general: mul bx (a_hi*b_lo) / mov cx,ax / mov ax,[bp+4] / mul [bp+0A]
//            / add cx,ax / mov ax,[bp+4] / mul bx / add dx,cx / ... / ret 8
//
// The prologue through the branch is 7 instructions; the simple tail adds 5 and
// the general tail 11. Nothing is data-dependent beyond which path is taken, so
// the replacement can be Faithful.
//
// Only the branch predicate and the two costs live here. The arithmetic itself
// is deliberately NOT restated: the hook drives the interpreter's own ALU
// primitives in the original's order, so the product AND the exit flags agree
// by construction instead of by a hand-derived flag rule. MUL leaves several
// flags architecturally undefined, and "undefined" still has to match the
// oracle bit for bit.
inline constexpr uint64_t kLongMulCostSimple = 12;
inline constexpr uint64_t kLongMulCostGeneral = 18;

// The `or bx,ax` at 5D55: the fast path needs both operands to fit in 16 bits.
inline bool long_mul_is_general(uint16_t a_hi, uint16_t b_hi) {
    return (b_hi | a_hi) != 0;
}

} // namespace skyroads
