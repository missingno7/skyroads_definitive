// Deterministic callback-side player for the original intro PCM.
//
// INTRO.SND is 32,100 unsigned 8-bit mono samples.  The recovered source
// submits it to the Sound Blaster with time constant 90, whose rational rate
// is 1,000,000 / (256 - 90) Hz.  This helper mixes that source directly into
// the product's stable 48 kHz signed-16 stereo device format without floating
// point, allocation, or an external resampler.
#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "audio_mixer.hpp"

namespace skyroads {

inline constexpr std::size_t kIntroPcmBytes = 32'100;
inline constexpr uint32_t kIntroSbTimeConstant = 90;
inline constexpr uint64_t kIntroRateNumerator = 1'000'000;
inline constexpr uint64_t kIntroRateDenominator =
    256u - kIntroSbTimeConstant;
inline constexpr uint64_t kIntroPhaseDenominator =
    kIntroRateDenominator * kAudioSampleRateHz;
inline constexpr uint64_t kIntroOutputFrames =
    (kIntroPcmBytes * kIntroPhaseDenominator +
     kIntroRateNumerator - 1u) /
    kIntroRateNumerator;

class IntroPcmPlayer {
public:
    explicit IntroPcmPlayer(
        const std::vector<uint8_t>& samples)
        : samples_(&samples) {
        if (samples.size() != kIntroPcmBytes) {
            throw std::invalid_argument(
                "INTRO.SND must contain exactly 32,100 bytes");
        }
    }

    void restart() {
        cursor_ = 0;
        phase_ = 0;
        output_frames_ = 0;
        active_ = true;
    }

    void stop() {
        active_ = false;
    }

    // Adds at most frame_count centered-mono frames to output and returns the
    // number that came from INTRO.SND.  The caller owns output initialization.
    std::size_t mix(
        AudioFrame* output,
        std::size_t frame_count) {
        if (frame_count != 0 && output == nullptr) {
            throw std::invalid_argument(
                "intro PCM output is null");
        }
        std::size_t mixed = 0;
        while (mixed < frame_count && active_) {
            if (cursor_ >= samples_->size()) {
                active_ = false;
                break;
            }
            const int16_t sample =
                pcm_u8_to_s16((*samples_)[cursor_]);
            output[mixed].left =
                saturating_add_s16(
                    output[mixed].left, sample);
            output[mixed].right =
                saturating_add_s16(
                    output[mixed].right, sample);
            ++mixed;
            ++output_frames_;
            phase_ += kIntroRateNumerator;
            while (phase_ >= kIntroPhaseDenominator) {
                phase_ -= kIntroPhaseDenominator;
                ++cursor_;
            }
        }
        if (cursor_ >= samples_->size()) {
            active_ = false;
        }
        return mixed;
    }

    bool active() const { return active_; }
    std::size_t source_cursor() const { return cursor_; }
    uint64_t output_frames() const { return output_frames_; }

private:
    const std::vector<uint8_t>* samples_;
    std::size_t cursor_ = 0;
    uint64_t phase_ = 0;
    uint64_t output_frames_ = 0;
    bool active_ = false;
};

} // namespace skyroads
