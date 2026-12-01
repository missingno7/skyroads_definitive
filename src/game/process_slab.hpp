// SkyRoads — process_slab() recovered from 1010:1B49.
//
// This is a PortForge-free semantic core.  It owns only typed gameplay state
// and deterministic SFX requests.  A future compatibility adapter may replay
// the ordered SFX tape at the original call points, but this header neither
// calls 1010:03C2 nor models its machine-level register/flag residue.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "sfx_event.hpp"

namespace skyroads {

inline constexpr uint16_t kSlabMask = 0x000F;
inline constexpr uint8_t kBrakeSlab = 0x02;
inline constexpr uint8_t kSuppliesSlab = 0x09;
inline constexpr uint8_t kSpeedSlab = 0x0A;
inline constexpr uint8_t kFireSlab = 0x0C;

inline constexpr int32_t kSlabSlowdown = 0x012F;
inline constexpr int32_t kSlabSpeedup = 0x012F;
inline constexpr int32_t kMinimumSpeed = 0;
inline constexpr int32_t kMaximumSpeed = 0x2AAA;
inline constexpr uint16_t kMaxFuel = 0x7530;
inline constexpr uint16_t kMaxOxy = 0x7530;
inline constexpr uint16_t kSuppliesFuelSfxThreshold =
    9 * (kMaxFuel / 10);
inline constexpr uint16_t kSuppliesOxySfxThreshold =
    9 * (kMaxOxy / 10);
inline constexpr uint16_t kNoCrash = 0;
inline constexpr uint16_t kExplosionCrash = 2;

// These are the source-level identities corroborated by the related original
// source.  Guest offsets stay in the compatibility/oracle layer:
// vx 54AC:54AE, crash_type 456E, burning_time 456A, fuel 5494, oxy B13C.
struct ProcessSlabState {
    int32_t vx = 0;
    uint16_t crash_type = 0;
    uint16_t burning_time = 0;
    uint16_t fuel = 0;
    uint16_t oxy = 0;
};

inline constexpr bool operator==(const ProcessSlabState& lhs,
                                 const ProcessSlabState& rhs) {
    return lhs.vx == rhs.vx &&
           lhs.crash_type == rhs.crash_type &&
           lhs.burning_time == rhs.burning_time &&
           lhs.fuel == rhs.fuel &&
           lhs.oxy == rhs.oxy;
}

inline constexpr bool operator!=(const ProcessSlabState& lhs,
                                 const ProcessSlabState& rhs) {
    return !(lhs == rhs);
}

// The state snapshot makes ordering part of the result.  In particular, the
// 1BA5 Supplies event sees the old fuel/oxy values, while the 1B7A Explosion
// event sees the crash_type/burning_time writes that precede it.  Both
// snapshots precede the common 1C10..1C58 vx clamp.
struct ProcessSlabSfxEmission {
    SfxEvent event = SfxEvent::Explosion;
    ProcessSlabState state_at_emission{};
};

inline constexpr std::size_t kProcessSlabSfxCapacity = 1;

struct ProcessSlabResult {
    uint8_t slab_nibble = 0;
    ProcessSlabState state{};
    std::array<ProcessSlabSfxEmission, kProcessSlabSfxCapacity>
        sfx_events{};
    std::size_t sfx_event_count = 0;
};

namespace process_slab_detail {

// 1BC4/1BCA and 1BDC/1BE2 are word-wise SUB/SBB and ADD/ADC.  Reproduce their
// modulo-2^32 result without relying on signed-overflow behavior in C++.
inline constexpr int32_t add_wrapped(int32_t value, int32_t delta) {
    constexpr int64_t kSigned32Modulus = INT64_C(0x100000000);
    int64_t sum = static_cast<int64_t>(value) + delta;
    if (sum > std::numeric_limits<int32_t>::max()) {
        sum -= kSigned32Modulus;
    } else if (sum < std::numeric_limits<int32_t>::min()) {
        sum += kSigned32Modulus;
    }
    return static_cast<int32_t>(sum);
}

inline void emit_sfx(ProcessSlabResult& result, SfxEvent event) {
    // 1010:1B49 can emit at most one SFX on any control-flow path.
    result.sfx_events[result.sfx_event_count++] =
        ProcessSlabSfxEmission{event, result.state};
}

} // namespace process_slab_detail

// The signed high-word checks at 1C10..1C47 are exactly a signed 32-bit clamp
// to [0, 0x2AAA].
inline constexpr int32_t clamp_vx(int32_t value) {
    if (value < kMinimumSpeed) return kMinimumSpeed;
    if (value > kMaximumSpeed) return kMaximumSpeed;
    return value;
}

inline ProcessSlabResult process_slab(
    const ProcessSlabState& input, uint16_t raw_slab) {
    ProcessSlabResult result;
    result.slab_nibble =
        static_cast<uint8_t>(raw_slab & kSlabMask); // 1B52
    result.state = input;

    switch (result.slab_nibble) {
    case kFireSlab:
        // 1B58..1B7A: crash_type is written first, then burning_time, then
        // EXPLOSION_SFX.  The two zero gates are independent.
        if (result.state.crash_type == kNoCrash) {
            result.state.crash_type = kExplosionCrash;
        }
        if (result.state.burning_time == 0) {
            result.state.burning_time = 1;
            process_slab_detail::emit_sfx(
                result, SfxEvent::Explosion);
        }
        break;

    case kSuppliesSlab:
        // 1B83..1BB1: NO_CRASH enables the resource test.  SUPPLIES_SFX is
        // emitted before both refills.
        if (result.state.crash_type == kNoCrash) {
            if (result.state.fuel < kSuppliesFuelSfxThreshold ||
                result.state.oxy < kSuppliesOxySfxThreshold) {
                process_slab_detail::emit_sfx(
                    result, SfxEvent::Supplies);
            }
            result.state.fuel = kMaxFuel;
            result.state.oxy = kMaxOxy;
        }
        break;

    case kBrakeSlab:
        // 1BBA..1BCA: burning suppresses the wrapped slowdown.
        if (result.state.burning_time == 0) {
            result.state.vx = process_slab_detail::add_wrapped(
                result.state.vx, -kSlabSlowdown);
        }
        break;

    case kSpeedSlab:
        // 1BD2..1BE2: burning suppresses the wrapped speedup.
        if (result.state.burning_time == 0) {
            result.state.vx = process_slab_detail::add_wrapped(
                result.state.vx, kSlabSpeedup);
        }
        break;

    default:
        break;
    }

    // Every slab value, including unknown nibbles, reaches the common clamp.
    result.state.vx = clamp_vx(result.state.vx);
    return result;
}

static_assert(kSuppliesFuelSfxThreshold == 0x6978);
static_assert(kSuppliesOxySfxThreshold == 0x6978);
static_assert(clamp_vx(-1) == 0);
static_assert(clamp_vx(0x2AAA) == 0x2AAA);
static_assert(clamp_vx(0x2AAB) == 0x2AAA);
static_assert(
    process_slab_detail::add_wrapped(
        std::numeric_limits<int32_t>::max(), 1) ==
    std::numeric_limits<int32_t>::min());
static_assert(
    process_slab_detail::add_wrapped(
        std::numeric_limits<int32_t>::min(), -1) ==
    std::numeric_limits<int32_t>::max());

} // namespace skyroads
