// Deterministic 64-bit hash of the authoritative SkyRoads gameplay state.
//
// Used by the verification harness (skyroads-verify) at authoritative
// simulation boundaries: after every fixed 36 Hz physics tick and at every
// control read.  The hash is FNV-1a 64 over an explicit, versioned,
// little-endian field serialization -- never over raw struct bytes, so
// padding, ABI and compiler choices cannot leak into it.
//
// Fields included (exact integer values, in this order):
//
//   GameplayState (src/game/gameplay_core.hpp), tag 0x01:
//     position.x (u32, 16.16 rows)   position.y (u16, 1/128 px)
//     position.z (u16, 1/128 px)     forward_velocity (s32, 16.16/tick)
//     steering_angle (s16)           sink_velocity (s16)
//     vertical_velocity (s16)        jump_velocity_adjustment (s32)
//     current_jump_adjusted (u16)    fuel (u16)   oxygen (u16)
//     crash (u16 enum)               crash_time (u16)
//     burning_time (u16)             vertical_acceleration (s16)
//     clock (u16, non-volatile Time) sound_started_at (u16)
//
//   GameplayPersistent (game_body locals crossing the tick back edge),
//   tag 0x02:
//     jump_adjusted, jumping, jump_start_height, on_ground, slippery,
//     sticky, sink_distance, previous_target_height (all u16)
//
//   GameplaySession extras (src/game/gameplay_session.hpp), tag 0x03:
//     computed_time, frame_time, last_demo_controls,
//     previous_warning_blink (u16), show_level_only (u8),
//     show_level_timer (u16)
//
//   GameplayConfig (immutable per road, hashed separately as context),
//   tag 0x04: road_length, gravity, oxygen_time, fuel_distance (u16),
//     adjust_jumps (u8)
//
//   StateHashHostTiming (host-owned clock state that decides how many ticks
//   the next frame runs; optional), tag 0x05: clock (u16 host Time),
//     timer_count (u8, IRQ divider TimCnt 0..9), cadence (u8),
//     road_end (u8)
//
// Excluded on purpose: SFX tapes (outputs, digested separately), adapter
// and presentation state (must not influence simulation), and the
// per-tick evidence fields of GameplayTickResult (road_word, hole,
// requested, movement), which are recomputed every tick.
//
// The static_asserts below fail when a state struct changes size, as a
// reminder to extend the serialization (and bump kStateHashVersion, which
// invalidates the golden fixtures under tests/expected/).
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "gameplay_session.hpp"

namespace skyroads {

inline constexpr uint16_t kStateHashVersion = 1;

class StateHasher {
public:
    StateHasher() { u16(kStateHashVersion); }

    void u8(uint8_t value) {
        value_ ^= value;
        value_ *= UINT64_C(1099511628211);
    }
    void u16(uint16_t value) {
        u8(static_cast<uint8_t>(value));
        u8(static_cast<uint8_t>(value >> 8));
    }
    void u32(uint32_t value) {
        u16(static_cast<uint16_t>(value));
        u16(static_cast<uint16_t>(value >> 16));
    }
    void u64(uint64_t value) {
        u32(static_cast<uint32_t>(value));
        u32(static_cast<uint32_t>(value >> 32));
    }
    void s16(int16_t value) { u16(static_cast<uint16_t>(value)); }
    void s32(int32_t value) { u32(static_cast<uint32_t>(value)); }
    void tag(uint8_t value) {
        u8(UINT8_C(0xC3));
        u8(value);
    }

    uint64_t value() const { return value_; }

private:
    uint64_t value_ = UINT64_C(14695981039346656037);
};

inline std::string state_hash_hex(uint64_t value) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx",
                  static_cast<unsigned long long>(value));
    return text;
}

struct StateHashHostTiming {
    uint16_t clock = 0;
    uint8_t timer_count = 0;
    uint8_t cadence = 0;
    bool road_end = false;
};

inline void hash_into(StateHasher& h, const GameplayState& s) {
    h.tag(0x01);
    h.u32(s.position.x);
    h.u16(s.position.y);
    h.u16(s.position.z);
    h.s32(s.forward_velocity);
    h.s16(s.steering_angle);
    h.s16(s.sink_velocity);
    h.s16(s.vertical_velocity);
    h.s32(s.jump_velocity_adjustment);
    h.u16(s.current_jump_adjusted);
    h.u16(s.fuel);
    h.u16(s.oxygen);
    h.u16(static_cast<uint16_t>(s.crash));
    h.u16(s.crash_time);
    h.u16(s.burning_time);
    h.s16(s.vertical_acceleration);
    h.u16(s.clock);
    h.u16(s.sound_started_at);
}

inline void hash_into(StateHasher& h, const GameplayPersistent& p) {
    h.tag(0x02);
    h.u16(p.jump_adjusted);
    h.u16(p.jumping);
    h.u16(p.jump_start_height);
    h.u16(p.on_ground);
    h.u16(p.slippery);
    h.u16(p.sticky);
    h.u16(p.sink_distance);
    h.u16(p.previous_target_height);
}

inline void hash_into(StateHasher& h, const GameplaySession& s) {
    hash_into(h, s.gameplay);
    hash_into(h, s.persistent);
    h.tag(0x03);
    h.u16(s.computed_time);
    h.u16(s.frame_time);
    h.u16(s.last_demo_controls);
    h.u16(s.previous_warning_blink);
    h.u8(s.show_level_only ? 1 : 0);
    h.u16(s.show_level_timer);
}

inline void hash_into(StateHasher& h, const GameplayConfig& c) {
    h.tag(0x04);
    h.u16(c.road_length);
    h.u16(c.gravity);
    h.u16(c.oxygen_time);
    h.u16(c.fuel_distance);
    h.u8(c.adjust_jumps ? 1 : 0);
}

inline void hash_into(StateHasher& h, const StateHashHostTiming& t) {
    h.tag(0x05);
    h.u16(t.clock);
    h.u8(t.timer_count);
    h.u8(t.cadence);
    h.u8(t.road_end ? 1 : 0);
}

// GameplayState only: the part a video adapter observes.
inline uint64_t gameplay_state_hash(const GameplayState& state) {
    StateHasher h;
    hash_into(h, state);
    return h.value();
}

// Complete session state (gameplay + persistent + session locals).
inline uint64_t session_state_hash(const GameplaySession& session) {
    StateHasher h;
    hash_into(h, session);
    return h.value();
}

// Session state plus host timing: everything that decides the future of a
// run given the same future inputs and the same immutable road.
inline uint64_t authoritative_state_hash(
    const GameplaySession& session,
    const StateHashHostTiming& timing) {
    StateHasher h;
    hash_into(h, session);
    hash_into(h, timing);
    return h.value();
}

// Drift guards: a new field changes the size and must be serialized above.
static_assert(sizeof(Coordinates) == 8, "Coordinates changed");
static_assert(sizeof(GameplayState) == 44, "GameplayState changed");
static_assert(sizeof(GameplayPersistent) == 16,
              "GameplayPersistent changed");
// 76: GameplaySession::physics_ticks (statistics only, deliberately not
// hashed; it never feeds back into the simulation).
static_assert(sizeof(GameplaySession) == 76,
              "GameplaySession changed");
static_assert(sizeof(GameplayConfig) == 10, "GameplayConfig changed");

} // namespace skyroads
