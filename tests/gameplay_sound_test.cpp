// GameplaySoundGate: when an effect still counts as playing for each sound
// device (game.c sound_fx_playing), the tone counts against the speaker's
// PIT-divisor lists, and effects started earlier in the same tick.
#include <cstdlib>
#include <iostream>
#include <string>

#include "gameplay_audio.hpp"
#include "gameplay_sound.hpp"

namespace {

using namespace skyroads;

int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

GameplayState at(std::uint16_t clock, std::uint16_t started = 0) {
    GameplayState s;
    s.clock = clock;
    s.sound_started_at = started;
    return s;
}

GameplaySfxTape tape_of(SfxEvent event, std::uint16_t clock) {
    GameplaySfxTape t;
    t.events[0].event = event;
    t.events[0].clock = clock;
    t.count = 1;
    return t;
}

} // namespace

int main() {
    const GameplaySfxTape none{};

    // The tone counts are the nonzero words of the speaker lists.
    for (std::size_t i = 0; i < kGameplaySfxCount; ++i) {
        const SpeakerSequenceView seq = speaker_sequence(static_cast<SfxEvent>(i));
        std::size_t n = 0;
        while (n < seq.size && seq.words[n] != 0) ++n;
        check(n + 1 == seq.size && kSpeakerSfxTicks[i] == n, "speaker tone count " + std::to_string(i));
    }

    // Sound Blaster: Time < sound_fx_time + 8, sound on or off.
    for (bool silent : {false, true}) {
        const GameplaySoundGate sb(GameplaySoundDevice::SoundBlaster, silent);
        check(sb.busy(at(107, 100), none) && !sb.busy(at(108, 100), none), "Sound Blaster: 8 ticks");
    }

    // PC speaker: nothing selected yet.
    GameplaySoundGate pc(GameplaySoundDevice::PcSpeaker, false);
    check(!pc.busy(at(5), none), "speaker: idle before any effect");
    // A bounce (2 tones) at clock 100 plays while Time - 100 < 2.
    pc.emitted(SfxEvent::Bounce, 100);
    check(pc.busy(at(100), none) && pc.busy(at(101), none) && !pc.busy(at(102), none), "speaker: bounce 2 ticks");
    // An explosion (13 tones).
    pc.emitted(SfxEvent::Explosion, 200);
    check(pc.busy(at(212), none) && !pc.busy(at(213), none), "speaker: explosion 13 ticks");
    // Effects already started this tick count, before the host hears of them.
    GameplaySoundGate fresh(GameplaySoundDevice::PcSpeaker, false);
    check(fresh.busy(at(300), tape_of(SfxEvent::Push, 300)), "speaker: same-tick effect counts");
    fresh.after_tick(tape_of(SfxEvent::Push, 300));
    check(fresh.busy(at(300), none) && !fresh.busy(at(301), none), "speaker: push 1 tick");
    // Clock wrap.
    GameplaySoundGate wrap(GameplaySoundDevice::PcSpeaker, false);
    wrap.emitted(SfxEvent::Supplies, 0xFFFE);
    check(wrap.busy(at(0x0003), none) && !wrap.busy(at(0x0004), none), "speaker: 16-bit clock wrap");
    // Sound off: gen_sound_fx leaves Sound_FX_Ptr alone, so nothing plays.
    GameplaySoundGate quiet(GameplaySoundDevice::PcSpeaker, true);
    quiet.emitted(SfxEvent::Explosion, 10);
    check(!quiet.busy(at(10), none) && !quiet.busy(at(10), tape_of(SfxEvent::Bounce, 10)), "speaker: silent");
    // A new road: the pointer rests on a terminator.
    pc.reset();
    check(!pc.busy(at(200), none), "speaker: reset");

    if (failures != 0) return EXIT_FAILURE;
    std::cout << "PASS gameplay-sound\n";
    return 0;
}
