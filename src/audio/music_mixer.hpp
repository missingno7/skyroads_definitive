// Standalone audible music and final audio-mix core.
//
// MusicArchive owns strict MUZAX parsing, MusicSequencer owns the
// target-proven 180 Hz OPL register semantics, and the vendored Nuked OPL3
// core turns those writes into deterministic 48 kHz PCM.  Device creation
// and callback plumbing intentionally remain outside this layer.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "music_archive.hpp"
#include "music_sequencer.hpp"
#include "audio_mixer.hpp"
#include "opl3.h"

namespace skyroads {

inline constexpr uint32_t kMusicTickRateHz = 180;
inline constexpr std::size_t kMusicCommandCapacity = 16;
inline constexpr std::size_t
    kMusicImmediateCommandBudget = 4'096;
inline constexpr std::size_t kMixScratchFrames = 256;

enum class MixerMusicCommandKind : uint8_t {
    StartSong,
    Stop,
};

struct MixerMusicCommand {
    MixerMusicCommandKind kind = MixerMusicCommandKind::Stop;
    uint8_t song_index = 0;
};

enum class MusicSubmitResult : uint8_t {
    Accepted,
    QueueFull,
    InvalidSong,
};

// One gameplay/control producer may submit fixed-size commands while one
// audio consumer renders.  Construction performs every archive decode and
// allocation.  On valid product assets render() takes no locks, allocates no
// memory, and bounds immediate command work per 180 Hz tick.
class MusicMixer {
public:
    explicit MusicMixer(const MusicArchive& archive);

    MusicMixer(const MusicMixer&) = delete;
    MusicMixer& operator=(const MusicMixer&) = delete;
    MusicMixer(MusicMixer&&) = delete;
    MusicMixer& operator=(MusicMixer&&) = delete;

    MusicSubmitResult start_song(std::size_t song_index);
    MusicSubmitResult stop();

    // Returns the number of frames produced while music was active.  Inactive
    // frames are always overwritten with digital silence.
    std::size_t render(
        AudioFrame* output,
        std::size_t frame_count);

    std::size_t pending_commands() const;

    // Consumer-side diagnostics.  Do not query concurrently with render().
    bool active() const { return active_; }
    bool faulted() const { return faulted_; }
    uint64_t playback_frames() const { return playback_frames_; }
    uint64_t sequencer_ticks() const { return sequencer_ticks_; }
    uint64_t register_write_count() const {
        return register_write_count_;
    }
    uint64_t register_write_digest() const {
        return register_write_digest_;
    }
    uint32_t cadence_phase() const { return cadence_phase_; }

private:
    void enqueue(MixerMusicCommand command);
    void drain_commands();
    void apply(MixerMusicCommand command);
    void reset_playback(std::size_t song_index);
    void tick_sequencer();
    void write_register(uint8_t address, uint8_t value);

    std::vector<MusicSequencer> sequencers_;
    opl3_chip chip_{};

    std::array<
        MixerMusicCommand,
        kMusicCommandCapacity> commands_{};
    std::atomic<uint64_t> read_cursor_{0};
    std::atomic<uint64_t> write_cursor_{0};

    // This belongs exclusively to the single control producer.  The audio
    // callback consumes the command ring but never reads this value, so a
    // repeated target play_song(n) request can be suppressed without a
    // callback-thread data race or a restart of the OPL sequencer.
    int requested_song_ = -1;

    bool active_ = false;
    bool faulted_ = false;
    std::size_t active_song_ = 0;
    // Units are "music ticks per second".  A value >= output rate causes a
    // tick before the next PCM frame.  Start uses exactly one output-rate
    // unit, so the first register batch is applied at frame zero.
    uint32_t cadence_phase_ = 0;
    uint64_t playback_frames_ = 0;
    uint64_t sequencer_ticks_ = 0;
    uint64_t register_write_count_ = 0;
    uint64_t register_write_digest_ =
        UINT64_C(14695981039346656037);
};

struct AudibleRenderResult {
    std::size_t sfx_frames = 0;
    std::size_t music_frames = 0;
};

// Final callback-facing composition seam.  It keeps the target-faithful SFX
// command tape intact, renders music independently, and performs one
// saturating signed-16 addition per channel.
class AudibleMixer {
public:
    AudibleMixer(
        const SfxArchive& sfx_archive,
        const MusicArchive& music_archive);

    AudibleMixer(const AudibleMixer&) = delete;
    AudibleMixer& operator=(const AudibleMixer&) = delete;
    AudibleMixer(AudibleMixer&&) = delete;
    AudibleMixer& operator=(AudibleMixer&&) = delete;

    AudioSubmitResult submit_sfx(
        const GameplayAudioCommandTape& tape) {
        return sfx_.submit(tape);
    }

    MusicSubmitResult start_song(std::size_t song_index) {
        return music_.start_song(song_index);
    }

    AudibleRenderResult render(
        AudioFrame* output,
        std::size_t frame_count);

private:
    AudioMixer sfx_;
    MusicMixer music_;
    std::array<
        AudioFrame,
        kMixScratchFrames> music_scratch_{};
};

} // namespace skyroads
