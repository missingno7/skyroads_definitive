// SkyRoads — native function replacements registered with the PortForge RM
// executor (port_forge tools/pf_game_hooks.hpp).
//
// Each entry here replaces one guest function with C++ at its entry address.
// The recovered logic lives in its own header as pure arithmetic; this file
// only adapts registers/memory and reproduces the original's exact exit state,
// so a caller — and a canonical digest — cannot tell the difference.
//
// CONTRACT. These are `Faithful` replacements: identical guest state INCLUDING
// the instruction count. That is only honest for a routine whose cost is
// constant per path, and the cost of each path is MEASURED, never estimated
// (see the per-hook notes). A data-dependent routine (the RLE blit) cannot make
// this claim and must be registered as `Platform` instead.
#pragma once

// Root-relative, resolved through the -I <port_forge> the build already
// passes: a path like "../port_forge/..." would resolve to a SECOND copy of
// these headers whenever a tool is compiled from the framework checkout, and
// #pragma once cannot dedupe two distinct files.
#include "src/platform/dos_rm/native_hooks.hpp"
#include "src/arch/x86_16/alu.hpp"

#include <vector>

#include "long_math.hpp"
#include "road_decoration.hpp"
#include "road_cell.hpp"
#include "rle_sprite.hpp"
#include "car_inside_tunnel.hpp"
#include "sprite_blit.hpp"

namespace pf::game {

// Optional observation tap on the ROAD rasterizers. Null in every shipped
// build — the cost is one branch per strip, not per pixel, and the paint path
// is untouched — but a calibration tool can install it and learn exactly which
// pixels the road owns without segmenting the finished framebuffer by colour.
struct StripObservation {
    uint16_t dest_seg = 0;
    uint8_t fill = 0;
    bool backward = false;
    const skyroads::StripSpan* spans = nullptr;
    size_t count = 0;
};
inline void (*g_strip_tap)(const StripObservation&) = nullptr;

namespace detail {
// Guest-memory accessors for the pure renderer code.
inline auto reader(Machine& m) {
    return [&m](uint16_t seg, uint16_t off) { return m.memory.read8(seg, off); };
}
inline auto writer(Machine& m) {
    return [&m](uint16_t seg, uint16_t off, uint8_t v) {
        m.memory.write8(seg, off, v);
    };
}
// Report a strip to the tap, if one is installed.
inline void tap_strip(Machine& m, uint16_t entry_si, uint8_t fill,
                      bool backward) {
    if (!g_strip_tap) return;
    std::vector<skyroads::StripSpan> spans;
    skyroads::strip_spans(reader(m), m.cpu.ds, entry_si, backward,
                          [&](const skyroads::StripSpan& s) {
                              spans.push_back(s);
                          });
    g_strip_tap({m.cpu.es, fill, backward, spans.data(), spans.size()});
}

// 1010:0533's own instruction cost. The composed 04C0 child cost is added by
// the adapter separately. These terms come directly from chunk_1.cpp:
// classification prefix + segment arithmetic + mirror route + terminal arm.
inline constexpr uint64_t car_inside_tunnel_self_cost(
    const skyroads::CarInsideTunnelResult& result) {
    if (result.arm == skyroads::CarInsideTunnelArm::UnsupportedRoadKind)
        return 23;

    uint64_t cost = 0;
    switch (result.road_kind) {
        case skyroads::kCarInsideTunnelRoadKindLow:
            cost = 13; // first kind compare, then the 0555 jump
            break;
        case skyroads::kCarInsideTunnelRoadKindMiddle:
            cost = 15; // second kind compare, then the 055F jump
            break;
        case skyroads::kCarInsideTunnelRoadKindHigh:
            cost = 16; // all three kind compares
            break;
        default:
            return 23; // unreachable for a supported semantic result
    }

    cost += 13; // 056C..058D: coordinate arithmetic and the signed-half test
    switch (result.segment.mirror) {
        case skyroads::CarInsideTunnelMirror::None:
            cost += 3; // cmp zero, jcc, jmp 05A4
            break;
        case skyroads::CarInsideTunnelMirror::Negative:
            cost += 4; // jmp 059B, then mov/sub/store
            break;
        case skyroads::CarInsideTunnelMirror::Zero:
            cost += 5; // cmp zero/jcc, then mov/sub/store
            break;
    }
    cost += result.arm ==
                    skyroads::CarInsideTunnelArm::ComparedClipMidpoint
                ? 27 // 05A4 test + table/midpoint decision + epilogue
                : 9; // 05A4 test + false-result arm + epilogue
    return cost;
}

} // namespace detail

// ---------------------------------------------------------------------------
// 1010:04C0 — the road-cell lookup (native/road_cell.hpp). Absorbed first under
// the inherited name "perspective transform"; it performs no projection at all,
// and renaming it was the first thing the scene probe paid for. See road_cell.hpp.
//
// Microsoft C NEAR proc: `enter 0,0` / `push si` / `push di` ... `leave` /
// `ret` (bytes C8 00 00 56 57 ...), so the arguments sit at SP+2/+4/+6 at entry
// and the return pops IP alone. The caller pops the three words (cdecl).
//
// Exit state, both paths (dos_re/skyroads_port recovery, confirmed against the
// disassembly): SI/DI/BP are saved and restored, so only AX/BX/CX/DX and FLAGS
// are caller-visible.
//
//   out of range (idx >= 0x142): AX=0, BX untouched, CX=128 (the divisor still
//     in CX from 04C9), DX=cross%128 (the 04D0 remainder), FLAGS from
//     `cmp si,0x142`.
//   in range: AX = the looked-up road word, BX=CX=offset, DX=idx%46, FLAGS
//     from the final `add cx,ax` at 051D.
//
// COST — measured over the replay corpus, not estimated (scratch probe,
// depth-counted entry->return, no occurrence cap):
//     myrun          29,628 calls: 104 instr x 29,625, 19 instr x 3
//     scripted_smoke 56,502 calls: 104 instr x 56,502
// Both paths are exactly constant. The rare 19-instruction path is real and
// does occur, so charging a single figure would silently break determinism.
inline void hook_get_slab(Machine& m, services::DosServices&) {
    CpuState& c = m.cpu;
    const uint16_t track_lo = runtime::arg16_near(m, 1);
    const uint16_t track_hi = runtime::arg16_near(m, 2);
    const uint16_t cross = runtime::arg16_near(m, 3);

    const skyroads::RoadCellResult r =
        skyroads::road_cell_offset(track_lo, track_hi, cross);

    // The prologue's pushes stay below SP after the return: dead to the
    // program, but plainly visible to a memory comparison. Reproduce them.
    runtime::leave_prologue_stack(m, /*locals=*/0, {c.si, c.di});

    if (!r.in_range) {
        c.ax = 0;
        c.cx = 0x80;      // the divisor from 04C9, never overwritten
        c.dx = r.rem128;  // the 04D0 remainder
        alu::cmp<16>(c, r.idx, 0x142);
        runtime::near_ret(m);
        runtime::charge_instructions(m, 19);
        return;
    }
    c.ax = m.memory.read16(c.ds, r.offset); // the word 0521 would read
    c.bx = r.offset;
    c.cx = r.offset;
    c.dx = r.rem46;
    alu::add<16>(c, r.add_lhs, r.add_rhs); // flags from `add cx,ax`
    runtime::near_ret(m);
    runtime::charge_instructions(m, 104);
}

// ---------------------------------------------------------------------------
// 1010:0533 — the gameplay collision predicate that decides whether the car is
// inside a tunnel (native/car_inside_tunnel.hpp).
//
// This is the first bottom-up gameplay collapse: the original calls 04C0, but
// the replacement invokes road_cell_offset directly and feeds that typed result
// into car_inside_tunnel. There is no internal hook dispatch or guest call
// frame.
//
// ABI: near cdecl, four words at SP+2..+8; `enter 6,0`, then saved SI/DI. AX,
// BX, CX, DX and FLAGS are live outputs, while BP/SI/DI are restored. The
// three exits retain flags from, respectively, `cmp kind,0500`, `cmp seg,25`,
// or `cmp row,midpoint`.
//
// COST: artifacts/generated/semantic/cost.json measured own costs 23/56/57/58
// over the current generated-baseline corpus.
// The formula in detail::car_inside_tunnel_self_cost also covers the other valid
// classification/mirror combinations. Add 04C0's exact 19/104 path cost
// because that child is now directly composed rather than executed.
inline void hook_car_inside_tunnel(Machine& m, services::DosServices&) {
    CpuState& c = m.cpu;
    const uint16_t entry_sp = c.sp;
    const uint16_t saved_bx = c.bx;
    const uint16_t saved_si = c.si;
    const uint16_t saved_di = c.di;
    const skyroads::CarInsideTunnelInput input{
        runtime::arg16_near(m, 1),
        runtime::arg16_near(m, 2),
        runtime::arg16_near(m, 3),
        runtime::arg16_near(m, 4),
    };

    // Direct semantic parent -> child composition.
    const skyroads::RoadCellResult road =
        skyroads::road_cell_offset(input.track_lo, input.track_hi, input.cross);

    // Reproduce the final dead-stack image of the outer frame and its absorbed
    // 04C0 call. `depth` is measured below the entry SP, which still points at
    // 0533's return IP. Locals are written below after semantic evaluation.
    auto dead = [&](uint16_t depth, uint16_t value) {
        m.memory.write16(
            c.ss, static_cast<uint16_t>(entry_sp - depth), value);
    };
    runtime::leave_prologue_stack(m, /*locals=*/6, {saved_si, saved_di});
    dead(14, input.cross);     // push [bp+08]
    dead(16, input.track_hi);  // push [bp+06]
    dead(18, input.track_lo);  // push [bp+04]
    dead(20, 0x0545);          // call 04C0 return IP
    dead(22, static_cast<uint16_t>(entry_sp - 2)); // 04C0's saved outer BP
    dead(24, saved_si);        // 04C0 push SI
    dead(26, saved_di);        // 04C0 push DI
    if (road.in_range) {
        // The last of 04C0's three runtime-helper calls is the simple 32-bit
        // multiply at 050A. Its arguments/return overwrite the two preceding
        // divide call frames; the second divide's saved BX/SI remain deeper.
        dead(28, 0x0000);       // multiplier high word
        dead(30, 0x000E);       // multiplier low word
        dead(32, 0x0000);       // (track / 0x10000) high word
        dead(34, input.track_hi);
        dead(36, 0x050D);       // multiply return IP
        dead(38, static_cast<uint16_t>(entry_sp - 22)); // saved 04C0 BP
        dead(40, 0x0000);       // second divide's saved BX
        dead(42, road.idx);     // second divide's saved SI
    }

    const skyroads::CarInsideTunnelResult result =
        skyroads::car_inside_tunnel(
        input, road,
        [&](const skyroads::RoadCellResult& cell) {
            return m.memory.read16(c.ds, cell.offset);
        },
        [&](uint16_t segment) {
            const uint16_t index = static_cast<uint16_t>(segment * 2u);
            // Original order is high table at 05C2, then low table at 05CB.
            const uint16_t high =
                m.memory.read16(c.ds, static_cast<uint16_t>(0x0098 + index));
            const uint16_t low =
                m.memory.read16(c.ds, static_cast<uint16_t>(0x004C + index));
            return skyroads::CarInsideTunnelClipBounds{low, high};
        });

    // The local words are real writes inside ENTER's six reserved bytes.
    dead(4, result.road_kind); // [bp-2]
    if (result.arm !=
        skyroads::CarInsideTunnelArm::UnsupportedRoadKind)
        dead(6, result.segment.value); // [bp-4], after optional mirror
    if (result.arm ==
        skyroads::CarInsideTunnelArm::ComparedClipMidpoint)
        dead(8, result.vertical_row); // [bp-6]

    // Reproduce 04C0's caller-visible result before replaying 0533's own ALU
    // sequence. This is compatibility residue only; the semantic decision above
    // already used the same RoadCellResult directly.
    if (!road.in_range) {
        c.ax = 0;
        c.bx = saved_bx;
        c.cx = 0x0080;
        c.dx = road.rem128;
        alu::cmp<16>(c, road.idx, skyroads::kCrossIndexLimit);
    } else {
        c.ax = result.road_word;
        c.bx = road.offset;
        c.cx = road.offset;
        c.dx = road.rem46;
        alu::add<16>(c, road.add_lhs, road.add_rhs);
    }

    c.ax = alu::and_<16>(
        c, c.ax, skyroads::kCarInsideTunnelRoadKindMask);
    alu::cmp<16>(
        c, result.road_kind, skyroads::kCarInsideTunnelRoadKindLow);
    if (result.road_kind != skyroads::kCarInsideTunnelRoadKindLow) {
        alu::cmp<16>(
            c, result.road_kind,
            skyroads::kCarInsideTunnelRoadKindMiddle);
        if (result.road_kind !=
            skyroads::kCarInsideTunnelRoadKindMiddle)
            alu::cmp<16>(
                c, result.road_kind,
                skyroads::kCarInsideTunnelRoadKindHigh);
    }

    if (result.arm ==
        skyroads::CarInsideTunnelArm::UnsupportedRoadKind) {
        c.ax = 0; // 05EC; MOV preserves the kind comparison's FLAGS
    } else {
        // 056C..05A4, in original ALU order.
        c.cx = skyroads::kCarInsideTunnelCrossUnit;
        c.ax = input.cross;
        c.dx = alu::sub<16>(c, c.dx, c.dx);
        alu::div<16>(c, c.cx);
        c.ax = alu::add<16>(
            c, c.ax, skyroads::kCarInsideTunnelCrossBias);
        c.cx = skyroads::kCarInsideTunnelSegmentWidth;
        c.dx = alu::sub<16>(c, c.dx, c.dx);
        alu::div<16>(c, c.cx);
        c.ax = skyroads::kCarInsideTunnelSegmentCenter;
        c.ax = alu::sub<16>(c, c.ax, c.dx);
        const uint16_t raw_segment = c.ax;
        alu::cmp<16>(c, raw_segment, 0x7FFF);
        if (result.segment.mirror ==
            skyroads::CarInsideTunnelMirror::Negative) {
            c.ax = 1;
            c.ax = alu::sub<16>(c, c.ax, raw_segment);
        } else {
            alu::cmp<16>(c, raw_segment, 0);
            if (result.segment.mirror ==
                skyroads::CarInsideTunnelMirror::Zero) {
                c.ax = 1;
                c.ax = alu::sub<16>(c, c.ax, raw_segment);
            }
        }
        alu::cmp<16>(
            c, result.segment.value,
            skyroads::kCarInsideTunnelSegmentLimit);

        if (result.arm == skyroads::CarInsideTunnelArm::SegmentCulled) {
            c.ax = 0; // final FLAGS remain from `cmp segment,0x25`
        } else {
            // 05AD..05DB. The semantic helper supplied the same lazily-read
            // bounds; this block only reconstructs register/flag residue.
            c.ax = input.height;
            c.ax = alu::add<16>(
                c, c.ax, skyroads::kCarInsideTunnelHeightBias);
            c.cx = skyroads::kCarInsideTunnelCrossUnit;
            c.dx = alu::sub<16>(c, c.dx, c.dx);
            alu::div<16>(c, c.cx);
            const uint16_t vertical_row = c.ax;
            c.bx = result.segment.value;
            c.bx = alu::shl<16>(c, c.bx, 1);
            c.ax = result.clip.high;
            c.bx = result.segment.value;
            c.bx = alu::shl<16>(c, c.bx, 1);
            c.ax = alu::add<16>(c, c.ax, result.clip.low);
            c.cx = 2;
            c.dx = alu::sub<16>(c, c.dx, c.dx);
            alu::div<16>(c, c.cx);
            c.cx = vertical_row;
            alu::cmp<16>(c, c.cx, c.ax);
            c.ax =
                result.inside_tunnel ? 1 : 0; // MOV preserves comparison FLAGS
        }
    }

    runtime::near_ret(m);
    const uint64_t road_cost = road.in_range ? 104 : 19;
    runtime::charge_instructions(
        m, road_cost + detail::car_inside_tunnel_self_cost(result));
}

// ---------------------------------------------------------------------------
// 1010:3153 / 1010:3190 — the RLE span rasterizer pair (native/rle_sprite.hpp):
// the dominant in-game render cost, painting every road tile as vertical
// strips of horizontal spans.
//
// These take their inputs in REGISTERS, not on the stack: SI is the stream
// cursor, DS the display-list segment, ES the destination, SS the DGROUP the
// fill table lives in. Near proc; DI/BP are push/pop-restored, ES/DS/SS
// untouched.
//
// Exit state (dos_re/skyroads_port, differentially verified over thousands of
// calls): AX=0x00FF, BX=index*4, DX low byte = the fill colour, SI = the cursor
// past the terminator, and CX = 0 when the strip painted at least one row, else
// only its low byte survives. Flags come from the loop's final `cmp al,0xFF`,
// which is always equal; the backward twin also leaves DF clear from its
// per-iteration `cld` when it ran.
//
// CONTRACT — Faithful, including the instruction count.
//
// That was not obvious: the cost looked data-dependent (one pass per painted
// pixel) and these were first written as Platform replacements with timing
// excluded. Excluding timing is UNSOUND here — real-mode guest-visible time is
// derived from the instruction count, so the guest reads back the difference
// and its own logic diverges (it did: thousands of bytes, traced to an audio
// state byte the guest computed from a time it observed).
//
// The cost is in fact an exact function of the control stream, because the
// interpreter counts a REP block as one instruction: see strip_cost in
// native/rle_sprite.hpp, measured over 28,945 calls per twin with zero
// ambiguity. Charging it exactly makes these Faithful and needs no exclusions
// at all.
// `bx` and `fill` MUST be the values read before painting: the destination
// segment can alias the display-list segment, so re-reading the stream after
// the strip is painted can see bytes the strip itself overwrote.
inline void rle_common_exit(Machine& m, uint16_t bx, uint8_t fill, bool ran,
                            uint16_t new_si) {
    CpuState& c = m.cpu;
    c.ax = 0x00FF;
    c.bx = bx;
    c.cx = ran ? 0 : static_cast<uint16_t>(c.cx & 0x00FF);
    c.dx = static_cast<uint16_t>((c.dx & 0xFF00) | fill);
    c.si = new_si;
    alu::cmp<8>(c, 0xFF, 0xFF); // the loop's terminating compare: always equal
}

inline void hook_rle_sprite_forward(Machine& m, services::DosServices&) {
    CpuState& c = m.cpu;
    const uint16_t entry_si = c.si;
    const uint8_t index = m.memory.read8(c.ds, entry_si);
    const uint16_t bx = static_cast<uint16_t>(index << 2);
    const uint8_t fill = m.memory.read8(
        c.ss, static_cast<uint16_t>(skyroads::kFillTableForward + bx));
    const bool ran =
        m.memory.read8(c.ds, static_cast<uint16_t>(entry_si + 3)) !=
        skyroads::kRleTerminator;
    const skyroads::StripShape shape =
        skyroads::strip_shape(detail::reader(m), c.ds, entry_si);
    detail::tap_strip(m, entry_si, fill, /*backward=*/false);
    const uint16_t si = skyroads::rle_sprite_forward(
        detail::reader(m), detail::writer(m), c.ss, c.ds, c.es, entry_si);
    rle_common_exit(m, bx, fill, ran, si);
    // `push di / push bp` (57 55): the words the prologue left below SP are
    // dead to the program but visible to a memory comparison.
    runtime::leave_pushed_words(m, {c.di, c.bp});
    runtime::near_ret(m);
    runtime::charge_instructions(m, skyroads::strip_cost(shape, false));
}

// The backward twin. Its row body is three instructions longer than the
// forward one (a per-iteration `cld` and its own addressing), which is why
// strip_cost carries a separate model per twin — assuming one model for both
// showed up as a 1,686-instruction drift and, through the time the guest
// reads, as a full behavioural fork.
inline void hook_rle_sprite_backward(Machine& m, services::DosServices&) {
    CpuState& c = m.cpu;
    const uint16_t entry_si = c.si;
    const uint8_t index = m.memory.read8(c.ds, entry_si);
    const uint16_t bx = static_cast<uint16_t>(index << 2);
    const uint8_t fill = m.memory.read8(
        c.ss, static_cast<uint16_t>(skyroads::kFillTableBackward + bx));
    const bool ran =
        m.memory.read8(c.ds, static_cast<uint16_t>(entry_si + 3)) !=
        skyroads::kRleTerminator;
    const skyroads::StripShape shape =
        skyroads::strip_shape(detail::reader(m), c.ds, entry_si);
    detail::tap_strip(m, entry_si, fill, /*backward=*/true);
    const uint16_t si = skyroads::rle_sprite_backward(
        detail::reader(m), detail::writer(m), c.ss, c.ds, c.es, entry_si);
    rle_common_exit(m, bx, fill, ran, si);
    if (ran) c.set_flag(flag::DF, false); // the per-iteration `cld` at 31C4
    runtime::leave_pushed_words(m, {c.di, c.bp}); // `push di / push bp`
    runtime::near_ret(m);
    runtime::charge_instructions(m, skyroads::strip_cost(shape, true));
}


// ---------------------------------------------------------------------------
// 1010:3A22 — the masked sprite blit (native/sprite_blit.hpp): the ship's flip
// onto the frame, 7,602 calls across the corpus.
//
// Register-argument routine, no stack args: DX = rows (the original is a
// do-while, so DX=0 means 0x10000), SI = source offset, BX = mask offset,
// DS = source, ES = destination, SS = the mask segment. It pushes nothing, so
// SI/DI/BX are live outputs at `ret`, not scratch.
//
// Exit state (dos_re/skyroads_port): the three cursors where the copy left
// them, DX=0 and CX=0 (both loop counters run out), and AL = the last byte an
// OPAQUE column copied — a fully transparent sprite leaves the caller's AX
// alone, because `mov al,[si]` at 3A2D is the only thing that ever writes it.
// FLAGS come from the final `add si,3` and then `dec dx`, which preserves the
// add's CF.
//
// COST — counted from the instruction stream, not fitted:
//   per row     mov di,si + mov cx,29                       = 2
//   per column  cmp + jcc + inc si + inc di + inc bx + loop  = 6, plus the
//               two moves an opaque column does not skip     = +2
//   row tail    add si,3 + dec dx + jcc                      = 3
//   once        ret                                          = 1
// so 179*rows + 2*opaque_columns + 1. The differential checks it per call.
inline void hook_sprite_blit(Machine& m, services::DosServices&) {
    CpuState& c = m.cpu;
    const uint32_t rows = c.dx ? c.dx : 0x10000u;
    const skyroads::SpriteBlitResult r =
        skyroads::sprite_blit(detail::reader(m), detail::writer(m), c.es, c.ds,
                              c.ss, c.si, c.bx, rows);
    c.si = r.si;
    c.di = r.di;
    c.bx = r.bx;
    c.dx = 0;
    c.cx = 0;
    if (r.wrote) c.ax = static_cast<uint16_t>((c.ax & 0xFF00) | r.last_value);
    // `add si,3` sets the flags, then `dec dx` overwrites all but CF.
    const uint16_t si_before = static_cast<uint16_t>(r.si - skyroads::kSpriteBlitRowSkip);
    alu::add<16>(c, si_before, skyroads::kSpriteBlitRowSkip);
    const bool add_cf = c.get_flag(flag::CF);
    alu::dec<16>(c, 1);
    c.set_flag(flag::CF, add_cf);
    runtime::near_ret(m);
    runtime::charge_instructions(m, 179ull * rows + 2ull * r.hits + 1ull);
}

// ---------------------------------------------------------------------------
// 1010:5D4C — the C runtime's 32x32 long multiply (native/long_math.hpp), the
// third-hottest entry point in the program at 721,711 calls over the corpus.
//
// Callee-cleanup: `ret 8` drops the two 32-bit arguments, so the hook returns
// with near_ret_pop rather than near_ret. `push bp` is the whole prologue, so
// one word goes below SP after the return.
//
// The arithmetic runs through the interpreter's OWN alu primitives in the
// original's order. That is not laziness: `mul` leaves flags the architecture
// calls undefined, and a replacement has to reproduce whatever the oracle
// actually leaves, which is a property of the ALU implementation and not of the
// instruction set. Driving the same code is the only way to be sure.
//
// COST — counted from the lifted stream: 7 instructions to the branch, then 5
// (simple) or 11 (general). Both paths are constant.
inline void hook_long_multiply(Machine& m, services::DosServices&) {
    CpuState& c = m.cpu;
    const uint16_t a_lo = runtime::arg16_near(m, 1);
    const uint16_t a_hi = runtime::arg16_near(m, 2);
    const uint16_t b_lo = runtime::arg16_near(m, 3);
    const uint16_t b_hi = runtime::arg16_near(m, 4);

    c.ax = a_hi;                    // 5D4F
    c.bx = b_hi;                    // 5D52
    alu::or_<16>(c, b_hi, a_hi);    // 5D55 — flags only; BX is overwritten next
    c.bx = b_lo;                    // 5D57
    const uint16_t saved_bp = c.bp; // `push bp` at 5D4C

    if (!skyroads::long_mul_is_general(a_hi, b_hi)) {
        c.ax = a_lo;                // 5D5C
        alu::mul<16>(c, c.bx);      // 5D5F — DX:AX = a_lo * b_lo
        runtime::leave_pushed_words(m, {saved_bp});
        runtime::near_ret_pop(m, 8);
        runtime::charge_instructions(m, skyroads::kLongMulCostSimple);
        return;
    }
    alu::mul<16>(c, c.bx);              // 5D67 — AX is a_hi: DX:AX = a_hi*b_lo
    c.cx = c.ax;                        // 5D69
    c.ax = a_lo;                        // 5D6B
    alu::mul<16>(c, b_hi);              // 5D6E — DX:AX = a_lo * b_hi
    c.cx = alu::add<16>(c, c.cx, c.ax); // 5D71
    c.ax = a_lo;                        // 5D73
    alu::mul<16>(c, c.bx);              // 5D76 — DX:AX = a_lo * b_lo
    c.dx = alu::add<16>(c, c.dx, c.cx); // 5D78
    runtime::leave_pushed_words(m, {saved_bp});
    runtime::near_ret_pop(m, 8);
    runtime::charge_instructions(m, skyroads::kLongMulCostGeneral);
}

// ---------------------------------------------------------------------------
// 1010:5D8C — the C runtime's 32/32 long divide, 1,327,384 calls over the
// corpus and the third-hottest entry point in the program.
//
// Callee-cleanup (`ret 8`); prologue `push bp / mov bp,sp / push bx / push si`.
// Read the POPS at 5DE5, do not infer the pushes: this routine saves BX and SI
// and never touches DI, and assuming the same pair as the multiply put a
// computed BX in the caller's register. The differential named it on the first
// run — "200 differ in CPU state (bx x200)".
//
//   fast   divisor high word zero: two 16-bit DIVs. 21 instructions flat.
//   general normalize by shifting divisor and dividend right together until
//          the divisor fits in 16 bits, divide, then correct the estimate down
//          by at most one. The shift loop is the only data-dependent part, and
//          its trip count is a property of the divisor, so the cost stays an
//          exact function of the inputs rather than an estimate.
//
// As with the multiply, the arithmetic is driven through the interpreter's own
// ALU in the original's order. That matters more here, not less: DIV leaves
// every arithmetic flag undefined, and the correction chain at 5DD3..5DDF
// branches on flags left by MUL and ADD.
inline void hook_long_divide(Machine& m, services::DosServices&) {
    CpuState& c = m.cpu;
    const uint16_t n_lo = runtime::arg16_near(m, 1); // [bp+4]  dividend lo
    const uint16_t n_hi = runtime::arg16_near(m, 2); // [bp+6]  dividend hi
    const uint16_t d_lo = runtime::arg16_near(m, 3); // [bp+8]  divisor lo
    const uint16_t d_hi = runtime::arg16_near(m, 4); // [bp+0A] divisor hi
    const uint16_t saved_bp = c.bp, saved_bx = c.bx, saved_si = c.si;
    uint64_t cost = 7 + 5; // prologue through the branch, plus the epilogue

    c.ax = d_hi;                 // 5D91
    alu::or_<16>(c, d_hi, d_hi); // 5D94 — flags only
    if (d_hi == 0) {
        c.cx = d_lo;             // 5D98
        c.ax = n_hi;             // 5D9B
        c.dx = alu::xor_<16>(c, c.dx, c.dx); // 5D9E
        alu::div<16>(c, c.cx);   // 5DA0 — AX = n_hi/d, DX = remainder
        c.bx = c.ax;             // 5DA2
        c.ax = n_lo;             // 5DA4
        alu::div<16>(c, c.cx);   // 5DA7 — the remainder is still in DX
        c.dx = c.bx;             // 5DA9
        cost += 9;
    } else {
        c.cx = c.ax;             // 5DAD  divisor hi
        c.bx = d_lo;             // 5DAF
        c.dx = n_hi;             // 5DB2
        c.ax = n_lo;             // 5DB5
        cost += 4;
        do {                     // 5DB8..5DC2, six instructions per turn
            c.cx = alu::shr<16>(c, c.cx, 1);
            c.bx = alu::rcr<16>(c, c.bx, 1);
            c.dx = alu::shr<16>(c, c.dx, 1);
            c.ax = alu::rcr<16>(c, c.ax, 1);
            alu::or_<16>(c, c.cx, c.cx);
            cost += 6;
        } while (c.cx != 0);

        alu::div<16>(c, c.bx);   // 5DC4 — the estimated quotient
        c.si = c.ax;             // 5DC6
        alu::mul<16>(c, d_hi);   // 5DC8 — q * divisor_hi
        const uint16_t tmp = c.ax; // 5DCB xchg ax,cx
        c.ax = c.cx;
        c.cx = tmp;
        c.ax = d_lo;             // 5DCC
        alu::mul<16>(c, c.si);   // 5DCF — q * divisor_lo
        c.dx = alu::add<16>(c, c.dx, c.cx); // 5DD1
        cost += 8;

        // The estimate is high by at most one. 5DD3..5DDF decide, in the
        // original's order, whether to take it back.
        bool decrement = c.get_flag(flag::CF); // 5DD3 jb
        if (!decrement) {
            alu::cmp<16>(c, c.dx, n_hi); // 5DD5
            cost += 2;
            const bool above = !c.get_flag(flag::CF) && !c.get_flag(flag::ZF);
            const bool below = c.get_flag(flag::CF);
            if (above) {
                decrement = true;        // 5DD8 ja, taken
            } else {
                cost += 1;               // 5DDA jb — executed either way
                if (!below) {
                    alu::cmp<16>(c, c.ax, n_lo); // 5DDC
                    cost += 2;                   // and 5DDF jbe
                    // jbe keeps the estimate; otherwise it was one too high
                    decrement = !(c.get_flag(flag::CF) || c.get_flag(flag::ZF));
                }
            }
        }
        if (decrement) {
            c.si = alu::dec<16>(c, c.si); // 5DE1
            cost += 1;
        }
        c.dx = alu::xor_<16>(c, c.dx, c.dx); // 5DE2
        const uint16_t q = c.si;             // 5DE4 xchg ax,si
        c.si = c.ax;
        c.ax = q;
        cost += 2;
    }
    c.si = saved_si; // 5DE5 pop si
    c.bx = saved_bx; // 5DE6 pop bx
    runtime::leave_pushed_words(m, {saved_bp, saved_bx, saved_si});
    runtime::near_ret_pop(m, 8);
    runtime::charge_instructions(m, cost);
}


// ---------------------------------------------------------------------------
// 1010:364F — the road-cell decoration dispatcher (native/road_decoration.hpp),
// 503,440 entries across the corpus.
//
// The first replacement here that CALLS GUEST CODE. It decides which shapes a
// road cell needs and emits each by calling the shared sprite blitter at
// 1010:38BF; the decision is recovered, the blitter keeps running as the
// original. runtime::call_guest_near pushes the same return address the
// original's `call` would have, so the blitter cannot tell the difference, and
// every instruction it executes is counted by the executor as it runs — which
// is why this hook charges only its OWN instructions.
//
// Every `cmp` goes through the interpreter's ALU in the original's order
// RELATIVE TO THE CALLS. That ordering is the whole reason the tree lives here
// and not in the pure header: on a path that ends with a comparison the exit
// FLAGS come from it, and on one that ends with a call they come from inside
// the blitter.
//
// No prologue, no saved registers, no writes of its own: on a path that emits
// nothing, every register is bit-identical to entry.
//
// COST — 9 for the spine plus 2 per executed test, counted from the lifted
// stream; charged per group as it executes rather than in one lump, so the
// guest clock advances in the same order the original advances it.
inline void hook_road_decoration(Machine& m, services::DosServices&) {
    CpuState& c = m.cpu;
    auto rd = [&](uint16_t off) { return m.memory.read16(c.ds, off); };
    // One `cmp word [off], imm` — the memory operand is read, then compared.
    auto test = [&](uint16_t off, uint16_t imm) {
        const uint16_t v = rd(off);
        alu::cmp<16>(c, v, imm);
        runtime::charge_instructions(m, 2); // the cmp and its jcc
        return v;
    };
    auto emit = [&](uint16_t shape, uint16_t return_ip) {
        c.ax = shape;                              // mov ax,imm16
        runtime::charge_instructions(m, 2);        // the mov and the call
        runtime::call_guest_near(m, skyroads::kSpriteBlitter, return_ip);
    };

    // 364F — group 1
    if (test(skyroads::kDecorV56, 0) == 0) {
        if (test(skyroads::kDecorV58, 0) != 0) {
            if (test(skyroads::kDecorC50, 1) == 1) emit(0x0000, 0x366A);
            if (test(skyroads::kDecorV5A, 0) == 0) emit(0x0001, 0x3677);
        }
    }
    // 3677 — group 2. The two `jae`/`jb` here are unsigned.
    const uint16_t c4e = test(skyroads::kDecorC4E, 3);
    if (c4e < 3) {
        if (test(skyroads::kDecorC50, 3) == 3) emit(0x0200, 0x368B);
        if (test(skyroads::kDecorC50, 3) >= 3) {
            if (test(skyroads::kDecorC52, 3) < 3) emit(0x0201, 0x369F);
        }
    }
    // 369F — group 3
    if (test(skyroads::kDecorC4E, 1) == 1) {
        if (test(skyroads::kDecorC50, 2) == 2)
            for (const auto& b : skyroads::kDecorBurst) emit(b.shape, b.return_ip);
    }
    // 36D1 — group 4
    if (test(skyroads::kDecorC4E, 4) < 4) {
        if (test(skyroads::kDecorC50, 4) == 4) {
            emit(0x0500, 0x36E5);
            if (test(skyroads::kDecorC52, 4) < 4) emit(0x0501, 0x36F2);
        }
    }
    runtime::near_ret(m);
    runtime::charge_instructions(m, 1); // the ret at 36F2
}

// ---------------------------------------------------------------------------

inline void register_hooks(runtime::RmHookTable& hooks) {
    hooks.add(0x1010, 0x0533,
              {"car_inside_tunnel", "rm.func.10100533",
               runtime::HookContract::Faithful, hook_car_inside_tunnel});
    hooks.add(0x1010, 0x364F,
              {"road_decoration", "rm.func.1010364F",
               runtime::HookContract::Faithful, hook_road_decoration});
    hooks.add(0x1010, 0x5D8C,
              {"long_divide", "rm.func.10105D8C",
               runtime::HookContract::Faithful, hook_long_divide});
    hooks.add(0x1010, 0x5D4C,
              {"long_multiply", "rm.func.10105D4C",
               runtime::HookContract::Faithful, hook_long_multiply});
    hooks.add(0x1010, 0x04C0,
              {"get_slab", "rm.func.101004C0",
               runtime::HookContract::Faithful, hook_get_slab});
    hooks.add(0x1010, 0x3153,
              {"rle_sprite_forward", "rm.func.10103153",
               runtime::HookContract::Faithful, hook_rle_sprite_forward});
    hooks.add(0x1010, 0x3190,
              {"rle_sprite_backward", "rm.func.10103190",
               runtime::HookContract::Faithful, hook_rle_sprite_backward});
    hooks.add(0x1010, 0x3A22,
              {"sprite_blit", "rm.func.10103A22",
               runtime::HookContract::Faithful, hook_sprite_blit});
}

} // namespace pf::game
