// Detached product audio-output seam for gameplay effects: SFX.SND samples
// (Sound Blaster) or the PC speaker's square-wave tones.
//
// GameplayAudio remains the authority for target-faithful command order.
// This class consumes those immutable commands and the product-owned
// SFX.SND decode.  It exposes one stable device format: 48 kHz, signed
// 16-bit, interleaved stereo.  Faithful playback is centered mono, so the
// two channels in every frame are bit-identical.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "gameplay_audio.hpp"
#include "sfx_archive.hpp"

namespace skyroads {

inline constexpr uint32_t kProductAudioSampleRateHz = 48'000;
inline constexpr std::size_t kProductAudioChannelCount = 2;
inline constexpr std::size_t kProductAudioCommandCapacity = 16;
inline constexpr uint32_t kProductSfxTimelineTicksPerSecond = 36;
inline constexpr uint32_t kProductSfxTimelineBufferedSeconds = 10;
inline constexpr std::size_t kProductSfxTimelineFrameCapacity =
    static_cast<std::size_t>(kProductAudioSampleRateHz) *
    kProductSfxTimelineBufferedSeconds;
inline constexpr int32_t kProductSfxSemanticPanLimit = 32'767;
// The PC speaker's output level: a full square wave at about -10 dBFS, near
// the loudness of the SFX.SND samples.
inline constexpr int32_t kProductSpeakerAmplitude = 10'000;
// Channel-2 divisors below this give tones above 20 kHz (1193182 / 60 =
// 19.9 kHz), which a speaker does not reproduce. Every effect word is >= 300.
inline constexpr uint16_t kProductSpeakerLowestAudibleDivisor = 60;

struct ProductAudioFrame {
    int16_t left = 0;
    int16_t right = 0;

    constexpr bool operator==(
        const ProductAudioFrame& other) const {
        return left == other.left && right == other.right;
    }
};

// The conversion deliberately uses the complete signed 16-bit range on the
// negative side and exact 256-step values everywhere:
//
//     0 -> -32768, 128 -> 0, 255 -> 32512
//
// It is integer-only and therefore independent of host floating-point modes.
inline constexpr int16_t product_pcm_u8_to_s16(uint8_t sample) {
    return static_cast<int16_t>(
        (static_cast<int32_t>(sample) - 128) * 256);
}

inline constexpr int16_t product_saturating_add_s16(
    int16_t left, int16_t right) {
    const int32_t sum =
        static_cast<int32_t>(left) +
        static_cast<int32_t>(right);
    return static_cast<int16_t>(
        sum > 32'767 ? 32'767 :
        sum < -32'768 ? -32'768 :
        sum);
}

enum class ProductSfxSpatialMode : uint8_t {
    // Target-faithful default: the original mono sample is copied bit-for-bit
    // to both output channels.
    FaithfulCentered,
    // Optional presentation enhancement.  The gameplay tape and event timing
    // remain untouched; only device-facing channel gains change.
    EqualPowerStereo,
};

struct ProductSfxPlaybackOptions {
    ProductSfxSpatialMode spatial_mode =
        ProductSfxSpatialMode::FaithfulCentered;
    int32_t semantic_pan = 0;
};

struct ProductSfxChannelGains {
    uint32_t left_q15 = 32'768;
    uint32_t right_q15 = 32'768;
};

// Deterministic integer equal-power law.  semantic_pan spans
// [-32767, +32767].  Q15 endpoint gain 32768 is exact unity; the center
// gains are equal and approximate 1/sqrt(2).  The implementation uses no
// floating point and is therefore stable across device callback builds.
ProductSfxChannelGains product_equal_power_sfx_gains(
    int32_t semantic_pan);

int16_t product_scale_s16_q15(
    int16_t sample, uint32_t gain_q15);

enum class ProductAudioSubmitResult : uint8_t {
    Accepted,
    QueueFull,
    InvalidTape,
    InvalidEvent,
    MetadataMismatch,
    UnsupportedCommand,
    InvalidSpatialOptions,
};

// A single-producer/single-consumer command seam.  submit() is intended for
// the gameplay thread and render() for the eventual device callback.  The
// fixed ring publishes a whole command tape atomically: a two-command
// StopSample/PlaySample restart can never be partially queued.
//
// The SfxArchive is borrowed, immutable, and must outlive the mixer.  No PCM
// data is copied into a growing queue.  At most sixteen small commands are
// pending and one finite source sample is active.
class ProductAudioMixer {
public:
    explicit ProductAudioMixer(const SfxArchive& archive);

    ProductAudioMixer(const ProductAudioMixer&) = delete;
    ProductAudioMixer& operator=(const ProductAudioMixer&) = delete;

    ProductAudioSubmitResult submit(
        const GameplayAudioCommandTape& tape);

    ProductAudioSubmitResult submit(
        const GameplayAudioCommandTape& tape,
        ProductSfxPlaybackOptions options);

    // Fills exactly frame_count frames, including trailing silence, and
    // returns the number of frames sourced from active PCM.  output must be
    // non-null when frame_count is nonzero.  No allocation, locking, or
    // gameplay-state mutation occurs on this consumer path.
    std::size_t render(
        ProductAudioFrame* output,
        std::size_t frame_count);

    std::size_t pending_commands() const;

    // The timer interrupt's step at a Time increment (miscasm.asm timint):
    // program PIT channel 2 with the selected effect's next word + 2 and move
    // the pointer on while the word is nonzero. ProductSfxTimeline calls it at
    // every 36 Hz tick boundary, before that tick's frames.
    void speaker_tick();

    uint16_t speaker_divisor() const { return speaker_divisor_; }

    // Consumer-side inspection for diagnostics/tests.  A platform adapter
    // must not query these concurrently with render().
    bool active() const {
        return active_;
    }

    SfxEvent active_event() const {
        return active_event_;
    }

    uint64_t active_output_cursor() const {
        return output_frame_cursor_;
    }

    uint64_t active_output_frames() const {
        return output_frame_count_;
    }

private:
    struct QueuedCommand {
        GameplayAudioCommand command{};
        ProductSfxPlaybackOptions options{};
    };

    ProductAudioSubmitResult validate(
        const GameplayAudioCommand& command) const;
    static bool valid_options(
        const ProductSfxPlaybackOptions& options);
    void drain_commands();
    void apply(const QueuedCommand& command);

    const SfxArchive* archive_;
    std::array<
        QueuedCommand,
        kProductAudioCommandCapacity> commands_{};
    std::atomic<uint64_t> read_cursor_{0};
    std::atomic<uint64_t> write_cursor_{0};

    int16_t speaker_sample();

    // PC speaker: gate (port 61h bits 0-1), Sound_FX_Ptr and channel 2.
    bool speaker_gate_ = false;
    bool speaker_selected_ = false;
    SfxEvent speaker_event_ = SfxEvent::Explosion;
    std::size_t speaker_cursor_ = 0;
    uint16_t speaker_divisor_ = 2;  // the terminator's 0 + 2, as at start
    uint64_t speaker_phase_ = 0;    // in 1/48000 PIT input ticks, within a period

    bool active_ = false;
    SfxEvent active_event_ = SfxEvent::Explosion;
    uint64_t output_frame_cursor_ = 0;
    uint64_t output_frame_count_ = 0;
    ProductSfxSpatialMode spatial_mode_ =
        ProductSfxSpatialMode::FaithfulCentered;
    ProductSfxChannelGains channel_gains_{};
};

// Product-owned deterministic source timeline for transient PCM.  Gameplay
// advances and programs this object; the host callback only drains frames
// that already exist.  Consequently callback size, frequency, and device
// queue depth cannot advance sample cursors or admit SFX commands.
class ProductSfxTimeline {
public:
    explicit ProductSfxTimeline(const SfxArchive& archive)
        : mixer_(archive),
          frames_(kProductSfxTimelineFrameCapacity) {}

    ProductAudioSubmitResult submit(
        const GameplayAudioCommandTape& tape,
        ProductSfxPlaybackOptions options = {});
    void advance_by(uint32_t logical_ticks);
    void begin_level();

    // Callback-facing nonauthoritative drain. Missing source frames become
    // host silence but never mutate the canonical source timeline.
    std::size_t drain(ProductAudioFrame* output,
                      std::size_t frame_count);

    uint64_t generated_frames() const { return generated_frames_; }
    uint64_t logical_ticks() const { return logical_ticks_; }
    uint64_t consumed_frames() const {
        return read_cursor_.load(std::memory_order_acquire);
    }
    uint64_t underrun_frames() const {
        return underrun_frames_.load(std::memory_order_acquire);
    }
    std::size_t queued_frames() const;

private:
    ProductAudioMixer mixer_;
    // Allocate the jitter buffer once on the control thread. The SDL callback
    // only indexes this fixed-size storage and never allocates.
    std::vector<ProductAudioFrame> frames_;
    std::atomic<uint64_t> read_cursor_{0};
    std::atomic<uint64_t> write_cursor_{0};
    std::atomic<uint64_t> underrun_frames_{0};
    uint32_t tick_phase_ = 0;
    uint64_t logical_ticks_ = 0;
    uint64_t generated_frames_ = 0;
};

} // namespace skyroads
