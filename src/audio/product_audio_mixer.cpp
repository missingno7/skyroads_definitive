#include "product_audio_mixer.hpp"

#include <limits>
#include <stdexcept>

namespace skyroads {
namespace {

constexpr bool valid_event(SfxEvent event) {
    return static_cast<std::size_t>(sfx_selector(event)) <
           kGameplaySfxCount;
}

uint64_t output_frame_count(const SfxSample& sample) {
    const uint64_t count =
        static_cast<uint64_t>(sample.unsigned_pcm.size());
    const uint64_t rate =
        static_cast<uint64_t>(sample.sample_rate_hz());
    if (rate == 0) {
        throw std::invalid_argument(
            "sampled product audio has a zero source rate");
    }
    if (count >
        std::numeric_limits<uint64_t>::max() /
            kProductAudioSampleRateHz) {
        throw std::overflow_error(
            "sampled product audio duration is not representable");
    }
    const uint64_t numerator =
        count * kProductAudioSampleRateHz;
    return numerator / rate +
           (numerator % rate != 0 ? 1u : 0u);
}

uint32_t rounded_sqrt_ratio_q15(uint32_t numerator) {
    constexpr uint64_t kDenominator =
        static_cast<uint64_t>(kProductSfxSemanticPanLimit) * 2u;
    constexpr uint64_t kQ15Squared = UINT64_C(1) << 30;
    const uint64_t target =
        static_cast<uint64_t>(numerator) * kQ15Squared;

    uint32_t low = 0;
    uint32_t high = 32'768;
    while (low < high) {
        const uint32_t middle =
            low + (high - low + 1u) / 2u;
        const uint64_t square =
            static_cast<uint64_t>(middle) * middle *
            kDenominator;
        if (square <= target) {
            low = middle;
        } else {
            high = middle - 1u;
        }
    }

    if (low == 32'768u) return low;
    const uint64_t lower =
        static_cast<uint64_t>(low) * low * kDenominator;
    const uint64_t upper =
        static_cast<uint64_t>(low + 1u) * (low + 1u) *
        kDenominator;
    return target - lower >= upper - target
        ? low + 1u
        : low;
}

} // namespace

ProductSfxChannelGains product_equal_power_sfx_gains(
    int32_t semantic_pan) {
    if (semantic_pan < -kProductSfxSemanticPanLimit ||
        semantic_pan > kProductSfxSemanticPanLimit) {
        throw std::out_of_range(
            "semantic SFX pan is outside [-32767, 32767]");
    }
    const uint32_t left_power = static_cast<uint32_t>(
        kProductSfxSemanticPanLimit - semantic_pan);
    const uint32_t right_power = static_cast<uint32_t>(
        kProductSfxSemanticPanLimit + semantic_pan);
    return {
        rounded_sqrt_ratio_q15(left_power),
        rounded_sqrt_ratio_q15(right_power),
    };
}

int16_t product_scale_s16_q15(
    int16_t sample, uint32_t gain_q15) {
    if (gain_q15 > 32'768u) {
        throw std::out_of_range("SFX Q15 gain exceeds unity");
    }
    const int64_t product =
        static_cast<int64_t>(sample) * gain_q15;
    const int64_t magnitude =
        product < 0 ? -product : product;
    const int64_t rounded =
        (magnitude + 16'384) / 32'768;
    return static_cast<int16_t>(
        product < 0 ? -rounded : rounded);
}

ProductAudioMixer::ProductAudioMixer(const SfxArchive& archive)
    : archive_(&archive) {
    if (archive.samples.size() != kGameplaySfxCount) {
        throw std::invalid_argument(
            "product audio requires exactly five SFX samples");
    }
    for (const SfxSample& sample : archive.samples) {
        if (sample.unsigned_pcm.empty()) {
            throw std::invalid_argument(
                "product audio cannot play an empty SFX sample");
        }
        (void)output_frame_count(sample);
    }
}

ProductAudioSubmitResult ProductAudioMixer::validate(
    const GameplayAudioCommand& command) const {
    if (!valid_event(command.event)) {
        return ProductAudioSubmitResult::InvalidEvent;
    }

    switch (command.kind) {
    case GameplayAudioCommandKind::StopSample:
        if (command.time_constant != 0 ||
            command.sample_rate_hz != 0 ||
            command.sample_count != 0) {
            return ProductAudioSubmitResult::MetadataMismatch;
        }
        return ProductAudioSubmitResult::Accepted;

    case GameplayAudioCommandKind::PlaySample: {
        const SfxSample& sample =
            archive_->samples[
                static_cast<std::size_t>(
                    sfx_selector(command.event))];
        if (command.time_constant != sample.time_constant ||
            command.sample_rate_hz != sample.sample_rate_hz() ||
            command.sample_count != sample.unsigned_pcm.size()) {
            return ProductAudioSubmitResult::MetadataMismatch;
        }
        return ProductAudioSubmitResult::Accepted;
    }

    case GameplayAudioCommandKind::EnableSpeaker:
        if (command.time_constant != 0 ||
            command.sample_rate_hz != 0 ||
            command.sample_count != 0) {
            return ProductAudioSubmitResult::MetadataMismatch;
        }
        return ProductAudioSubmitResult::Accepted;
    }
    return ProductAudioSubmitResult::UnsupportedCommand;
}

ProductAudioSubmitResult ProductAudioMixer::submit(
    const GameplayAudioCommandTape& tape) {
    return submit(tape, ProductSfxPlaybackOptions{});
}

bool ProductAudioMixer::valid_options(
    const ProductSfxPlaybackOptions& options) {
    switch (options.spatial_mode) {
    case ProductSfxSpatialMode::FaithfulCentered:
        return options.semantic_pan == 0;
    case ProductSfxSpatialMode::EqualPowerStereo:
        return
            options.semantic_pan >=
                -kProductSfxSemanticPanLimit &&
            options.semantic_pan <=
                kProductSfxSemanticPanLimit;
    }
    return false;
}

ProductAudioSubmitResult ProductAudioMixer::submit(
    const GameplayAudioCommandTape& tape,
    ProductSfxPlaybackOptions options) {
    if (tape.count > tape.commands.size()) {
        return ProductAudioSubmitResult::InvalidTape;
    }
    if (!valid_options(options)) {
        return ProductAudioSubmitResult::InvalidSpatialOptions;
    }

    for (std::size_t index = 0; index != tape.count; ++index) {
        const ProductAudioSubmitResult result =
            validate(tape.commands[index]);
        if (result != ProductAudioSubmitResult::Accepted) {
            return result;
        }
    }

    const uint64_t write =
        write_cursor_.load(std::memory_order_relaxed);
    const uint64_t read =
        read_cursor_.load(std::memory_order_acquire);
    const uint64_t pending = write - read;
    if (pending > kProductAudioCommandCapacity ||
        tape.count >
            kProductAudioCommandCapacity -
                static_cast<std::size_t>(pending)) {
        return ProductAudioSubmitResult::QueueFull;
    }

    for (std::size_t index = 0; index != tape.count; ++index) {
        commands_[
            static_cast<std::size_t>(
                (write + index) %
                kProductAudioCommandCapacity)] =
            {tape.commands[index], options};
    }
    // One release publishes the complete tape.  The consumer cannot observe
    // the StopSample half of a restart without its PlaySample successor.
    write_cursor_.store(
        write + tape.count,
        std::memory_order_release);
    return ProductAudioSubmitResult::Accepted;
}

std::size_t ProductAudioMixer::pending_commands() const {
    const uint64_t write =
        write_cursor_.load(std::memory_order_acquire);
    const uint64_t read =
        read_cursor_.load(std::memory_order_acquire);
    const uint64_t pending = write - read;
    if (pending > kProductAudioCommandCapacity) {
        return kProductAudioCommandCapacity;
    }
    return static_cast<std::size_t>(pending);
}

void ProductAudioMixer::apply(
    const QueuedCommand& queued) {
    const GameplayAudioCommand& command = queued.command;
    switch (command.kind) {
    case GameplayAudioCommandKind::StopSample:
        active_ = false;
        output_frame_cursor_ = 0;
        output_frame_count_ = 0;
        return;

    case GameplayAudioCommandKind::PlaySample: {
        active_event_ = command.event;
        const SfxSample& sample =
            archive_->samples[
                static_cast<std::size_t>(
                    sfx_selector(active_event_))];
        output_frame_cursor_ = 0;
        output_frame_count_ = output_frame_count(sample);
        spatial_mode_ = queued.options.spatial_mode;
        channel_gains_ =
            spatial_mode_ ==
                    ProductSfxSpatialMode::EqualPowerStereo
                ? product_equal_power_sfx_gains(
                      queued.options.semantic_pan)
                : ProductSfxChannelGains{};
        active_ = output_frame_count_ != 0;
        return;
    }

    case GameplayAudioCommandKind::EnableSpeaker:
        // gen_sound_fx: speaker on, Sound_FX_Ptr at the effect's first word.
        // The tone itself starts at the next timer step.
        speaker_gate_ = true;
        speaker_selected_ = true;
        speaker_event_ = command.event;
        speaker_cursor_ = 0;
        return;
    }
}

void ProductAudioMixer::speaker_tick() {
    drain_commands();
    uint16_t word = 0;
    if (speaker_selected_) {
        const SpeakerSequenceView sequence = speaker_sequence(speaker_event_);
        if (speaker_cursor_ < sequence.size) word = sequence.words[speaker_cursor_];
        if (word != 0) ++speaker_cursor_;
    }
    speaker_divisor_ = gameplay_speaker_programmed_divisor(word);
}

// One output frame of the channel-2 square wave (mode 3: high for half the
// divisor's input ticks, low for the other half), averaged over the frame so
// tones far above the output rate, such as the terminator's divisor 2
// (about 597 kHz, which no speaker reproduces), come out as silence.
int16_t ProductAudioMixer::speaker_sample() {
    if (!speaker_gate_) return 0;
    // Above the audible band (1193182 / 60 = 19.9 kHz) the cone does not
    // follow: the terminator's divisor 2 is about 597 kHz. Averaging alone
    // would leave each frame's partial cycle as an aliased whine.
    if (speaker_divisor_ < kProductSpeakerLowestAudibleDivisor) {
        speaker_phase_ = 0;
        return 0;
    }
    constexpr uint64_t kFrame = kPitInputFrequency;  // one output frame, in 1/48000 PIT ticks
    const uint64_t period = uint64_t(speaker_divisor_) * kProductAudioSampleRateHz;
    const uint64_t half = period / 2u;
    const auto high_until = [&](uint64_t x) {
        return (x / period) * half + std::min<uint64_t>(x % period, half);
    };
    const uint64_t start = speaker_phase_;
    const uint64_t high = high_until(start + kFrame) - high_until(start);
    speaker_phase_ = (start + kFrame) % period;
    const int64_t level = (2 * int64_t(high) - int64_t(kFrame)) * kProductSpeakerAmplitude /
                          int64_t(kFrame);
    return static_cast<int16_t>(level);
}

void ProductAudioMixer::drain_commands() {
    uint64_t read =
        read_cursor_.load(std::memory_order_relaxed);
    const uint64_t write =
        write_cursor_.load(std::memory_order_acquire);
    while (read != write) {
        apply(commands_[
            static_cast<std::size_t>(
                read % kProductAudioCommandCapacity)]);
        ++read;
    }
    read_cursor_.store(read, std::memory_order_release);
}

std::size_t ProductAudioMixer::render(
    ProductAudioFrame* output,
    std::size_t frame_count) {
    if (output == nullptr && frame_count != 0) {
        throw std::invalid_argument(
            "product audio output is null");
    }

    drain_commands();
    std::size_t audible_frames = 0;
    for (std::size_t frame = 0;
         frame != frame_count; ++frame) {
        ProductAudioFrame value{};
        const int16_t speaker = speaker_sample();
        if (active_) {
            const SfxSample& sample =
                archive_->samples[
                    static_cast<std::size_t>(
                        sfx_selector(active_event_))];
            const uint64_t source_index =
                (output_frame_cursor_ *
                 sample.sample_rate_hz()) /
                kProductAudioSampleRateHz;
            const int16_t mono = product_pcm_u8_to_s16(
                sample.unsigned_pcm[
                    static_cast<std::size_t>(source_index)]);
            if (spatial_mode_ ==
                ProductSfxSpatialMode::FaithfulCentered) {
                value = {mono, mono};
            } else {
                value = {
                    product_scale_s16_q15(
                        mono, channel_gains_.left_q15),
                    product_scale_s16_q15(
                        mono, channel_gains_.right_q15),
                };
            }
            ++audible_frames;
            ++output_frame_cursor_;
            if (output_frame_cursor_ == output_frame_count_) {
                active_ = false;
            }
        }
        if (speaker != 0) {
            value.left = product_saturating_add_s16(value.left, speaker);
            value.right = product_saturating_add_s16(value.right, speaker);
            ++audible_frames;
        }
        output[frame] = value;
    }
    return audible_frames;
}

std::size_t ProductSfxTimeline::queued_frames() const {
    const uint64_t write =
        write_cursor_.load(std::memory_order_acquire);
    const uint64_t read =
        read_cursor_.load(std::memory_order_acquire);
    const uint64_t queued = write - read;
    return static_cast<std::size_t>(std::min<uint64_t>(
        queued, kProductSfxTimelineFrameCapacity));
}

void ProductSfxTimeline::advance_by(uint32_t logical_ticks) {
    if (logical_ticks == 0) return;
    if (logical_ticks > kProductSfxTimelineTicksPerSecond * 10u)
        throw std::runtime_error(
            "product SFX timeline advanced by more than ten seconds");
    const uint64_t numerator =
        static_cast<uint64_t>(logical_ticks) * kProductAudioSampleRateHz +
        tick_phase_;
    const uint64_t frame_count =
        numerator / kProductSfxTimelineTicksPerSecond;

    const uint64_t read =
        read_cursor_.load(std::memory_order_acquire);
    const uint64_t write =
        write_cursor_.load(std::memory_order_relaxed);
    const uint64_t queued = write - read;
    if (queued > kProductSfxTimelineFrameCapacity ||
        frame_count > kProductSfxTimelineFrameCapacity - queued)
        throw std::runtime_error(
            "product SFX canonical queue is full");

    // Tick by tick: the speaker steps at each Time increment, then that
    // tick's frames are rendered (the same frames in total as one block).
    uint64_t produced = 0;
    for (uint32_t tick = 0; tick != logical_ticks; ++tick) {
        const uint64_t tick_numerator =
            static_cast<uint64_t>(kProductAudioSampleRateHz) + tick_phase_;
        const uint64_t tick_frames =
            tick_numerator / kProductSfxTimelineTicksPerSecond;
        tick_phase_ = static_cast<uint32_t>(
            tick_numerator % kProductSfxTimelineTicksPerSecond);
        mixer_.speaker_tick();
        const uint64_t end = produced + tick_frames;
        while (produced != end) {
            const std::size_t offset = static_cast<std::size_t>(
                (write + produced) % kProductSfxTimelineFrameCapacity);
            const std::size_t contiguous = std::min<std::size_t>(
                static_cast<std::size_t>(end - produced),
                kProductSfxTimelineFrameCapacity - offset);
            (void)mixer_.render(frames_.data() + offset, contiguous);
            produced += contiguous;
        }
    }
    generated_frames_ += frame_count;
    logical_ticks_ += logical_ticks;
    write_cursor_.store(write + frame_count,
                        std::memory_order_release);
}

ProductAudioSubmitResult ProductSfxTimeline::submit(
    const GameplayAudioCommandTape& tape,
    ProductSfxPlaybackOptions options) {
    return mixer_.submit(tape, options);
}

void ProductSfxTimeline::begin_level() {
    GameplayAudioCommandTape stop;
    stop.commands[0].kind = GameplayAudioCommandKind::StopSample;
    stop.commands[0].event = SfxEvent::Explosion;
    stop.count = 1;
    (void)mixer_.submit(stop);
}

std::size_t ProductSfxTimeline::drain(
    ProductAudioFrame* output, std::size_t frame_count) {
    if (output == nullptr && frame_count != 0)
        throw std::invalid_argument(
            "product SFX timeline output is null");
    uint64_t read =
        read_cursor_.load(std::memory_order_relaxed);
    const uint64_t write =
        write_cursor_.load(std::memory_order_acquire);
    const std::size_t available = static_cast<std::size_t>(
        std::min<uint64_t>(write - read, frame_count));
    for (std::size_t index = 0; index != available; ++index)
        output[index] = frames_[static_cast<std::size_t>(
            (read + index) % kProductSfxTimelineFrameCapacity)];
    for (std::size_t index = available; index != frame_count; ++index)
        output[index] = {};
    read += available;
    read_cursor_.store(read, std::memory_order_release);
    underrun_frames_.fetch_add(frame_count - available,
                               std::memory_order_release);
    return available;
}

} // namespace skyroads
