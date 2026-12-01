// Faithful, detached gameplay-audio command model.
//
// Gameplay emits one of five selectors.  In sampled mode the original
// dispatcher stops any current DMA transfer and starts the matching unsigned
// 8-bit mono SFX.SND record.  In PC-speaker mode it enables the speaker gate
// and selects a zero-terminated PIT-divisor sequence.  The timer model below
// preserves the original 180 Hz IRQ cadence, its two 36 Hz logical updates per
// ten IRQs, pointer advance rule, and the deliberate +2 applied to every PIT
// channel-2 divisor (including the zero terminator).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include "sfx_archive.hpp"

namespace skyroads {

inline constexpr uint16_t kGameplaySoundFxLength = 8;
inline constexpr uint16_t kPitTimerReload = UINT16_C(0x19E4);
inline constexpr uint32_t kPitInputFrequency = 1'193'182;
inline constexpr uint8_t kTimerCounterReset = 9;

enum class GameplayAudioBackend : uint8_t {
    SoundBlaster,
    PcSpeaker,
};

enum class GameplayAudioCommandKind : uint8_t {
    EnableSpeaker,
    StopSample,
    PlaySample,
};

struct GameplayAudioCommand {
    GameplayAudioCommandKind kind =
        GameplayAudioCommandKind::EnableSpeaker;
    SfxEvent event = SfxEvent::Explosion;
    uint8_t time_constant = 0;
    uint32_t sample_rate_hz = 0;
    std::size_t sample_count = 0;

    constexpr bool operator==(
        const GameplayAudioCommand& other) const {
        return kind == other.kind &&
               event == other.event &&
               time_constant == other.time_constant &&
               sample_rate_hz == other.sample_rate_hz &&
               sample_count == other.sample_count;
    }
};

struct GameplayAudioCommandTape {
    std::array<GameplayAudioCommand, 2> commands{};
    std::size_t count = 0;

    const GameplayAudioCommand& operator[](
        std::size_t index) const {
        if (index >= count) {
            throw std::out_of_range(
                "gameplay audio command index is outside the tape");
        }
        return commands[index];
    }
};

struct SpeakerSequenceView {
    const uint16_t* words = nullptr;
    std::size_t size = 0;
};

namespace gameplay_audio_detail {

inline constexpr std::array<uint16_t, 14> kExplosionSpeaker{{
    15000, 9000, 17000, 11000, 10000, 12000, 17000,
    20000, 25000, 7000, 6000, 11000, 9000, 0,
}};
inline constexpr std::array<uint16_t, 3> kBounceSpeaker{{
    4000, 1700, 0,
}};
inline constexpr std::array<uint16_t, 2> kPushSpeaker{{
    15000, 0,
}};
inline constexpr std::array<uint16_t, 6> kFuelOutSpeaker{{
    5000, 5000, 5000, 5000, 5000, 0,
}};
inline constexpr std::array<uint16_t, 7> kSuppliesSpeaker{{
    500, 1000, 500, 1000, 300, 500, 0,
}};
inline constexpr std::array<SpeakerSequenceView, kGameplaySfxCount>
    kSpeakerSequences{{
        {kExplosionSpeaker.data(), kExplosionSpeaker.size()},
        {kBounceSpeaker.data(), kBounceSpeaker.size()},
        {kPushSpeaker.data(), kPushSpeaker.size()},
        {kFuelOutSpeaker.data(), kFuelOutSpeaker.size()},
        {kSuppliesSpeaker.data(), kSuppliesSpeaker.size()},
    }};

} // namespace gameplay_audio_detail

inline constexpr SpeakerSequenceView speaker_sequence(
    SfxEvent event) {
    const std::size_t index =
        static_cast<std::size_t>(sfx_selector(event));
    if (index >= gameplay_audio_detail::kSpeakerSequences.size()) {
        throw std::out_of_range(
            "gameplay SFX selector has no speaker sequence");
    }
    return gameplay_audio_detail::kSpeakerSequences[index];
}

inline constexpr uint16_t gameplay_speaker_programmed_divisor(
    uint16_t sequence_word) {
    return static_cast<uint16_t>(sequence_word + 2u);
}

struct GameplayTimerTick {
    uint8_t counter_before = 0;
    uint8_t counter_after = 0;
    bool nonvolatile_tick = false;
    bool chain_bios_timer = false;
    bool program_speaker = false;
    uint16_t sequence_word = 0;
    uint16_t programmed_divisor = 0;
    bool speaker_audible = false;
};

class GameplayAudio {
public:
    explicit GameplayAudio(const SfxArchive& archive)
        : archive_(&archive) {
        if (archive.samples.size() != kGameplaySfxCount) {
            throw std::invalid_argument(
                "gameplay audio requires exactly five SFX samples");
        }
    }

    void set_backend(GameplayAudioBackend backend) {
        backend_ = backend;
    }

    GameplayAudioBackend backend() const {
        return backend_;
    }

    void set_silence(bool silence) {
        silence_ = silence;
    }

    bool silence() const {
        return silence_;
    }

    uint16_t time() const {
        return time_;
    }

    void set_time(uint16_t time) {
        time_ = time;
    }

    uint16_t sound_started_at() const {
        return sound_started_at_;
    }

    uint8_t timer_counter() const {
        return timer_counter_;
    }

    void set_timer_counter(uint8_t counter) {
        timer_counter_ = counter;
    }

    void begin_level(uint16_t current_time = 0) {
        time_ = current_time;
        sound_started_at_ = static_cast<uint16_t>(
            current_time - kGameplaySoundFxLength);
        speaker_sequence_selected_ = false;
        speaker_gate_enabled_ = false;
        speaker_event_ = SfxEvent::Explosion;
        speaker_cursor_ = 0;
    }

    bool speaker_gate_enabled() const {
        return speaker_gate_enabled_;
    }

    std::size_t speaker_cursor() const {
        return speaker_cursor_;
    }

    uint16_t speaker_word() const {
        if (!speaker_sequence_selected_) return 0;
        const SpeakerSequenceView sequence =
            skyroads::speaker_sequence(speaker_event_);
        if (speaker_cursor_ >= sequence.size) return 0;
        return sequence.words[speaker_cursor_];
    }

    GameplayAudioCommandTape dispatch(
        SfxEvent event, uint16_t current_time) {
        time_ = current_time;
        sound_started_at_ = current_time;

        GameplayAudioCommandTape tape;
        if (silence_) return tape;

        if (backend_ == GameplayAudioBackend::SoundBlaster) {
            const SfxSample& sample = archive_->sample(event);
            tape.commands[0] = {
                GameplayAudioCommandKind::StopSample,
                event,
                0,
                0,
                0,
            };
            tape.commands[1] = {
                GameplayAudioCommandKind::PlaySample,
                event,
                sample.time_constant,
                sample.sample_rate_hz(),
                sample.unsigned_pcm.size(),
            };
            tape.count = 2;
            return tape;
        }

        speaker_sequence_selected_ = true;
        speaker_event_ = event;
        speaker_cursor_ = 0;
        speaker_gate_enabled_ = true;
        tape.commands[0] = {
            GameplayAudioCommandKind::EnableSpeaker,
            event,
            0,
            0,
            0,
        };
        tape.count = 1;
        return tape;
    }

    bool sound_fx_playing(uint16_t current_time) const {
        if (backend_ == GameplayAudioBackend::SoundBlaster) {
            const uint16_t deadline = static_cast<uint16_t>(
                sound_started_at_ + kGameplaySoundFxLength);
            return current_time < deadline;
        }
        return speaker_word() != 0;
    }

    GameplayTimerTick timer_interrupt() {
        GameplayTimerTick result;
        result.counter_before = timer_counter_;
        if (timer_counter_ == 0 || timer_counter_ == 5) {
            result.nonvolatile_tick = true;
            time_ = static_cast<uint16_t>(time_ + 1u);
            result.program_speaker = true;
            result.sequence_word = speaker_word();
            if (result.sequence_word != 0) {
                ++speaker_cursor_;
            }
            result.programmed_divisor =
                gameplay_speaker_programmed_divisor(
                    result.sequence_word);
            result.speaker_audible =
                backend_ == GameplayAudioBackend::PcSpeaker &&
                speaker_gate_enabled_ &&
                result.sequence_word != 0;
        }

        timer_counter_ = static_cast<uint8_t>(timer_counter_ - 1u);
        if ((timer_counter_ & UINT8_C(0x80)) != 0) {
            timer_counter_ = kTimerCounterReset;
            result.chain_bios_timer = true;
        }
        result.counter_after = timer_counter_;
        return result;
    }

private:
    const SfxArchive* archive_;
    GameplayAudioBackend backend_ =
        GameplayAudioBackend::SoundBlaster;
    bool silence_ = false;
    uint16_t time_ = 0;
    uint16_t sound_started_at_ = 0;
    uint8_t timer_counter_ = 0;
    bool speaker_sequence_selected_ = false;
    bool speaker_gate_enabled_ = false;
    SfxEvent speaker_event_ = SfxEvent::Explosion;
    std::size_t speaker_cursor_ = 0;
};

} // namespace skyroads
