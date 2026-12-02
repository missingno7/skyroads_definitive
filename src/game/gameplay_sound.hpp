// SkyRoads — which sound device the game drives, and when a sound effect
// still counts as playing (game.c gen_sound_fx / sound_fx_playing).
//
// gameplay_tick asks "is a sound playing?" before it starts a bounce sound.
// The original answers per device:
//
//   Sound Blaster (sbport != 0): Time < sound_fx_time + SOUND_FX_LEN (8), with
//     sound_fx_time = Time at every gen_sound_fx, sound on or off.
//   PC speaker (sbport == 0): *Sound_FX_Ptr != 0. gen_sound_fx points
//     Sound_FX_Ptr at the effect's zero-terminated PIT-divisor list (only when
//     the sound is on), and the timer interrupt moves it one word on at each
//     Time increment while the word is nonzero. An effect of n tones is thus
//     playing while Time - start < n, and a silent game never plays one.
//
// Sound_FX_Ptr lives in the sound driver (miscasm.asm), not among the game's
// variables, so the gate is owned by whoever drives the game (the session's
// host, a replay stepper) and follows the effects as they are emitted. The
// game state and its hash are the same for both devices.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "gameplay_core.hpp"
#include "sfx_event.hpp"

namespace skyroads {

enum class GameplaySoundDevice : std::uint8_t {
    SoundBlaster = 0,
    PcSpeaker = 1,
};

// Tones per effect: the nonzero words of game.c's explosion_sfx, bounce_sfx,
// push_sfx, fuelout_sfx and supplies_sfx (gameplay_audio.hpp holds the words).
inline constexpr std::array<std::uint16_t, 5> kSpeakerSfxTicks{{13, 2, 1, 5, 6}};

class GameplaySoundGate {
public:
    GameplaySoundGate() = default;
    GameplaySoundGate(GameplaySoundDevice device, bool silent) : device_(device), silent_(silent) {}

    GameplaySoundDevice device() const { return device_; }
    bool silent() const { return silent_; }

    // sound_fx_playing() at the bounce test of a tick. `tick` holds the
    // effects this tick has already started (they precede the test in the
    // original and so count).
    bool busy(const GameplayState& state, const GameplaySfxTape& tick) const {
        if (device_ == GameplaySoundDevice::SoundBlaster)
            return gameplay_detail::timer_sound_playing(state);
        bool selected = selected_;
        SfxEvent event = event_;
        std::uint16_t started = started_;
        if (tick.count != 0 && !silent_) {
            selected = true;
            event = tick.events[tick.count - 1].event;
            started = tick.events[tick.count - 1].clock;
        }
        if (!selected) return false;
        const std::uint16_t elapsed = static_cast<std::uint16_t>(state.clock - started);
        return elapsed < kSpeakerSfxTicks[static_cast<std::size_t>(sfx_selector(event))];
    }

    // After a tick: the effects it started, in order (after_tick), or one at
    // a time as a host receives them (emitted).
    void after_tick(const GameplaySfxTape& tick) {
        if (tick.count != 0) emitted(tick.events[tick.count - 1].event, tick.events[tick.count - 1].clock);
    }
    void emitted(SfxEvent event, std::uint16_t clock) {
        if (silent_) return;
        selected_ = true;
        event_ = event;
        started_ = clock;
    }

    // A new road: the pointer rests on a terminator (nothing plays).
    void reset() { selected_ = false; }

private:
    GameplaySoundDevice device_ = GameplaySoundDevice::SoundBlaster;
    bool silent_ = false;
    bool selected_ = false;
    SfxEvent event_ = SfxEvent::Explosion;
    std::uint16_t started_ = 0;
};

} // namespace skyroads
