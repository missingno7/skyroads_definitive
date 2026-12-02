#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "gameplay_audio.hpp"
#include "product_audio_mixer.hpp"
#include "sfx_archive.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + path);
    input.seekg(0, std::ios::end);
    const std::streamoff length = input.tellg();
    if (length < 0) throw std::runtime_error("cannot size " + path);
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(length));
    if (!bytes.empty()) {
        input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!input) throw std::runtime_error("cannot read " + path);
    return bytes;
}

class Fnv1a64 {
public:
    void byte(uint8_t value) {
        value_ ^= value;
        value_ *= UINT64_C(1099511628211);
    }

    void u16(uint16_t value) {
        byte(static_cast<uint8_t>(value));
        byte(static_cast<uint8_t>(value >> 8));
    }

    void u32(uint32_t value) {
        u16(static_cast<uint16_t>(value));
        u16(static_cast<uint16_t>(value >> 16));
    }

    void u64(uint64_t value) {
        u32(static_cast<uint32_t>(value));
        u32(static_cast<uint32_t>(value >> 32));
    }

    uint64_t value() const {
        return value_;
    }

private:
    uint64_t value_ = UINT64_C(14695981039346656037);
};

std::string hex64(uint64_t value) {
    std::ostringstream output;
    output << std::hex << std::setfill('0')
           << std::setw(16) << value;
    return output.str();
}

uint64_t archive_digest(const skyroads::SfxArchive& archive) {
    Fnv1a64 hash;
    hash.u64(archive.samples.size());
    for (const auto& sample : archive.samples) {
        hash.byte(sample.time_constant);
        hash.u32(sample.sample_rate_hz());
        hash.u64(sample.unsigned_pcm.size());
        for (uint8_t value : sample.unsigned_pcm) {
            hash.byte(value);
        }
    }
    return hash.value();
}

uint64_t frame_digest(
    const std::vector<skyroads::ProductAudioFrame>& frames,
    std::size_t count) {
    Fnv1a64 hash;
    hash.u64(count);
    for (std::size_t index = 0; index != count; ++index) {
        hash.u16(static_cast<uint16_t>(frames[index].left));
        hash.u16(static_cast<uint16_t>(frames[index].right));
    }
    return hash.value();
}

uint64_t expected_frame_count(
    const skyroads::SfxSample& sample) {
    const uint64_t numerator =
        static_cast<uint64_t>(sample.unsigned_pcm.size()) *
        skyroads::kProductAudioSampleRateHz;
    const uint64_t rate = sample.sample_rate_hz();
    return numerator / rate +
           (numerator % rate != 0 ? 1u : 0u);
}

skyroads::GameplayAudioCommandTape sampled_tape(
    const skyroads::SfxArchive& archive,
    skyroads::SfxEvent event) {
    skyroads::GameplayAudio audio(archive);
    audio.set_backend(
        skyroads::GameplayAudioBackend::SoundBlaster);
    return audio.dispatch(event, 0);
}

void check_conversion_contract() {
    check(
        skyroads::kProductAudioSampleRateHz == 48'000,
        "stable output rate");
    check(
        skyroads::kProductAudioChannelCount == 2,
        "stable output channel count");
    check(
        skyroads::product_pcm_u8_to_s16(0) == -32768,
        "unsigned zero conversion");
    check(
        skyroads::product_pcm_u8_to_s16(128) == 0,
        "unsigned center conversion");
    check(
        skyroads::product_pcm_u8_to_s16(255) == 32512,
        "unsigned maximum conversion");
}

std::array<uint64_t, skyroads::kGameplaySfxCount>
check_all_waveforms(const skyroads::SfxArchive& archive) {
    constexpr std::array<uint64_t, 5> kExpectedFrames{{
        47'796, 30'918, 7'761, 4'800, 46'620,
    }};
    // Digests cover the exact active interleaved little-endian signed-16
    // stereo streams, including the frame count as a little-endian u64.
    constexpr std::array<uint64_t, 5> kExpectedDigests{{
        UINT64_C(0xf3c58c2fdcabd583),
        UINT64_C(0xb406c01613524d0b),
        UINT64_C(0xf6d6d9f410c9960e),
        UINT64_C(0x745ad6d01ef2195f),
        UINT64_C(0xdf44f3e5ffcc141f),
    }};

    std::array<uint64_t, skyroads::kGameplaySfxCount> digests{};
    std::size_t resampling_mutants_caught = 0;
    for (std::size_t selector = 0;
         selector != skyroads::kGameplaySfxCount; ++selector) {
        const auto event =
            static_cast<skyroads::SfxEvent>(selector);
        const auto& sample = archive.sample(event);
        const uint64_t expected_count =
            expected_frame_count(sample);
        check(
            expected_count == kExpectedFrames[selector],
            "output frame count " + std::to_string(selector));

        skyroads::ProductAudioMixer mixer(archive);
        check(
            mixer.submit(sampled_tape(archive, event)) ==
                skyroads::ProductAudioSubmitResult::Accepted,
            "sample tape accepted " + std::to_string(selector));

        std::vector<skyroads::ProductAudioFrame> frames(
            static_cast<std::size_t>(expected_count) + 7u,
            {123, -456});
        const std::size_t audible =
            mixer.render(frames.data(), frames.size());
        check(
            audible == expected_count,
            "active frame count " + std::to_string(selector));
        check(
            !mixer.active(),
            "sample lifetime ends " + std::to_string(selector));

        bool rounded_index_mutant_differs = false;
        for (uint64_t frame = 0; frame != expected_count; ++frame) {
            const uint64_t source_index =
                (frame * sample.sample_rate_hz()) /
                skyroads::kProductAudioSampleRateHz;
            const int16_t expected =
                skyroads::product_pcm_u8_to_s16(
                    sample.unsigned_pcm[
                        static_cast<std::size_t>(source_index)]);
            const auto& actual =
                frames[static_cast<std::size_t>(frame)];
            check(
                actual.left == expected &&
                    actual.right == expected,
                "waveform sample " + std::to_string(selector) +
                    ":" + std::to_string(frame));

            const uint64_t rounded_source_index = std::min<uint64_t>(
                sample.unsigned_pcm.size() - 1u,
                (frame * sample.sample_rate_hz() +
                 skyroads::kProductAudioSampleRateHz / 2u) /
                    skyroads::kProductAudioSampleRateHz);
            const int16_t rounded_mutant =
                skyroads::product_pcm_u8_to_s16(
                    sample.unsigned_pcm[
                        static_cast<std::size_t>(
                            rounded_source_index)]);
            if (rounded_mutant != expected) {
                rounded_index_mutant_differs = true;
            }
        }
        check(
            rounded_index_mutant_differs,
            "rounded-index resampling mutant " +
                std::to_string(selector));
        resampling_mutants_caught +=
            rounded_index_mutant_differs ? 1u : 0u;

        for (std::size_t frame =
                 static_cast<std::size_t>(expected_count);
             frame != frames.size(); ++frame) {
            check(
                frames[frame] ==
                    skyroads::ProductAudioFrame{},
                "trailing silence " +
                    std::to_string(selector));
        }

        digests[selector] = frame_digest(
            frames, static_cast<std::size_t>(expected_count));
        check(
            digests[selector] == kExpectedDigests[selector],
            "waveform digest " + std::to_string(selector) +
                " differs: " + hex64(digests[selector]));
    }
    check(
        resampling_mutants_caught == skyroads::kGameplaySfxCount,
        "all rounded-index resampling mutants caught");
    return digests;
}

void check_stop_restart_and_immutability(
    const skyroads::SfxArchive& archive) {
    const uint64_t before_archive = archive_digest(archive);
    skyroads::GameplayAudio gameplay(archive);
    gameplay.set_backend(
        skyroads::GameplayAudioBackend::SoundBlaster);
    const auto tape =
        gameplay.dispatch(skyroads::SfxEvent::Bounce, 77);
    const uint16_t time_before = gameplay.time();
    const uint16_t started_before = gameplay.sound_started_at();
    const uint8_t timer_before = gameplay.timer_counter();

    skyroads::ProductAudioMixer mixer(archive);
    check(
        mixer.submit(tape) ==
            skyroads::ProductAudioSubmitResult::Accepted,
        "initial bounce accepted");
    std::array<skyroads::ProductAudioFrame, 257> first{};
    check(
        mixer.render(first.data(), first.size()) == first.size(),
        "initial bounce prefix");

    // A repeated StopSample/PlaySample pair must restart at source byte zero,
    // even when it names the already active sample.
    check(
        mixer.submit(tape) ==
            skyroads::ProductAudioSubmitResult::Accepted,
        "retrigger accepted");
    std::array<skyroads::ProductAudioFrame, 257> restarted{};
    check(
        mixer.render(restarted.data(), restarted.size()) ==
            restarted.size(),
        "restarted bounce prefix");
    check(
        restarted == first,
        "same-event retrigger starts at frame zero");

    // Deliberate missing-restart mutant: simply continue the first playback.
    // Its next block must differ from a real restarted block.
    skyroads::ProductAudioMixer no_restart_mutant(archive);
    check(
        no_restart_mutant.submit(tape) ==
            skyroads::ProductAudioSubmitResult::Accepted,
        "missing-restart mutant setup");
    std::array<skyroads::ProductAudioFrame, 257> discarded{};
    std::array<skyroads::ProductAudioFrame, 257> continued{};
    (void)no_restart_mutant.render(
        discarded.data(), discarded.size());
    (void)no_restart_mutant.render(
        continued.data(), continued.size());
    check(
        continued != restarted,
        "missing-restart mutation caught");

    skyroads::GameplayAudioCommandTape stop;
    stop.commands[0] = tape.commands[0];
    stop.count = 1;
    check(
        mixer.submit(stop) ==
            skyroads::ProductAudioSubmitResult::Accepted,
        "standalone stop accepted");
    std::array<skyroads::ProductAudioFrame, 64> silence;
    silence.fill({1, -1});
    check(
        mixer.render(silence.data(), silence.size()) == 0,
        "stop cancels active sample before output");
    check(
        std::all_of(
            silence.begin(),
            silence.end(),
            [](const skyroads::ProductAudioFrame& frame) {
                return frame ==
                       skyroads::ProductAudioFrame{};
            }),
        "stop produces centered digital silence");
    check(!mixer.active(), "stop clears active lifetime");

    check(
        gameplay.time() == time_before &&
            gameplay.sound_started_at() == started_before &&
            gameplay.timer_counter() == timer_before,
        "mixer does not mutate GameplayAudio");
    check(
        archive_digest(archive) == before_archive,
        "mixer does not mutate SfxArchive");
}

void check_order_capacity_and_rejections(
    const skyroads::SfxArchive& archive) {
    const auto explosion =
        sampled_tape(archive, skyroads::SfxEvent::Explosion);
    const auto bounce =
        sampled_tape(archive, skyroads::SfxEvent::Bounce);

    skyroads::ProductAudioMixer ordered(archive);
    check(
        ordered.submit(explosion) ==
            skyroads::ProductAudioSubmitResult::Accepted &&
            ordered.submit(bounce) ==
            skyroads::ProductAudioSubmitResult::Accepted,
        "ordered tapes accepted");
    skyroads::ProductAudioFrame first{};
    check(
        ordered.render(&first, 1) == 1,
        "ordered queue produces a frame");
    const int16_t bounce_first =
        skyroads::product_pcm_u8_to_s16(
            archive.sample(skyroads::SfxEvent::Bounce)
                .unsigned_pcm.front());
    check(
        first == skyroads::ProductAudioFrame{
            bounce_first, bounce_first},
        "later FIFO restart wins before callback output");

    skyroads::GameplayAudioCommandTape stop;
    stop.commands[0] = explosion.commands[0];
    stop.count = 1;
    skyroads::ProductAudioMixer bounded(archive);
    for (std::size_t index = 0;
         index != skyroads::kProductAudioCommandCapacity - 1u;
         ++index) {
        check(
            bounded.submit(stop) ==
                skyroads::ProductAudioSubmitResult::Accepted,
            "bounded queue fill " + std::to_string(index));
    }
    check(
        bounded.pending_commands() ==
            skyroads::kProductAudioCommandCapacity - 1u,
        "bounded queue reports fifteen commands");
    check(
        bounded.submit(explosion) ==
            skyroads::ProductAudioSubmitResult::QueueFull,
        "two-command tape rejected when one slot remains");
    check(
        bounded.pending_commands() ==
            skyroads::kProductAudioCommandCapacity - 1u,
        "queue-full rejection is atomic");
    skyroads::ProductAudioFrame silent{1, 1};
    check(
        bounded.render(&silent, 1) == 0 &&
            silent == skyroads::ProductAudioFrame{},
        "rejected tape leaves no partial play command");
    check(
        bounded.pending_commands() == 0,
        "callback drains bounded queue");

    skyroads::ProductAudioMixer rejected(archive);
    auto wrong_metadata = explosion;
    ++wrong_metadata.commands[1].sample_rate_hz;
    check(
        rejected.submit(wrong_metadata) ==
            skyroads::ProductAudioSubmitResult::MetadataMismatch,
        "sample-rate metadata mutation rejected");
    check(
        rejected.pending_commands() == 0,
        "metadata rejection queues nothing");

    auto wrong_stop = stop;
    wrong_stop.commands[0].sample_count = 1;
    check(
        rejected.submit(wrong_stop) ==
            skyroads::ProductAudioSubmitResult::MetadataMismatch,
        "stop metadata mutation rejected");

    auto invalid_event = stop;
    invalid_event.commands[0].event =
        static_cast<skyroads::SfxEvent>(255);
    check(
        rejected.submit(invalid_event) ==
            skyroads::ProductAudioSubmitResult::InvalidEvent,
        "invalid selector rejected");

    // PC speaker: gen_sound_fx enables the speaker and points at the
    // effect's words; each timer step (36 Hz) programs word + 2 and moves on
    // while the word is nonzero. Bounce is {4000, 1700, 0}.
    {
        skyroads::GameplayAudio speaker(archive);
        speaker.set_backend(skyroads::GameplayAudioBackend::PcSpeaker);
        skyroads::ProductAudioMixer pc(archive);
        std::vector<skyroads::ProductAudioFrame> out(1333);
        auto crossings = [&]() {
            int n = 0;
            for (std::size_t i = 1; i < out.size(); ++i)
                if ((out[i - 1].left < 0) != (out[i].left < 0)) ++n;
            return n;
        };
        auto all_quiet = [&]() {
            for (const auto& f : out)
                if (std::abs(int(f.left)) > 2 * skyroads::kProductSpeakerAmplitude / 100) return false;
            return true;
        };
        pc.speaker_tick();
        (void)pc.render(out.data(), out.size());
        check(all_quiet() && pc.speaker_divisor() == 2, "speaker silent before any effect");
        check(pc.submit(speaker.dispatch(skyroads::SfxEvent::Bounce, 0)) ==
                  skyroads::ProductAudioSubmitResult::Accepted,
              "speaker command accepted");
        (void)pc.render(out.data(), out.size());
        check(all_quiet(), "the tone starts at the next timer step, not at the call");
        pc.speaker_tick();
        (void)pc.render(out.data(), out.size());
        // 1193182 / 4002 = 298.1 Hz: about 2 * 298.1 / 36 = 16.6 crossings per tick.
        check(pc.speaker_divisor() == 4002 && std::abs(crossings() - 17) <= 1, "first bounce tone");
        check(out[0] == skyroads::ProductAudioFrame{out[0].left, out[0].left}, "speaker is centred mono");
        pc.speaker_tick();
        (void)pc.render(out.data(), out.size());
        // 1193182 / 1702 = 701 Hz: about 38.9 crossings per tick.
        check(pc.speaker_divisor() == 1702 && std::abs(crossings() - 39) <= 1, "second bounce tone");
        pc.speaker_tick();
        (void)pc.render(out.data(), out.size());
        check(pc.speaker_divisor() == 2 && all_quiet(), "terminator: divisor 2, silence");
        pc.speaker_tick();
        check(pc.speaker_divisor() == 2, "the pointer rests on the terminator");
    }

    auto invalid_tape = explosion;
    invalid_tape.count = 3;
    check(
        rejected.submit(invalid_tape) ==
            skyroads::ProductAudioSubmitResult::InvalidTape,
        "oversized command tape rejected");
}

std::vector<skyroads::ProductAudioFrame> render_timed_sfx(
    const skyroads::SfxArchive& archive,
    const std::vector<std::size_t>& callback_partitions) {
    skyroads::ProductSfxTimeline timeline(archive);
    timeline.begin_level();
    timeline.advance_by(2);
    check(
        timeline.submit(
            sampled_tape(archive, skyroads::SfxEvent::Bounce),
            {}) == skyroads::ProductAudioSubmitResult::Accepted,
        "timestamped SFX accepted");
    timeline.advance_by(2);
    check(timeline.generated_frames() == 5'333,
          "logical tick conversion retains fractional phase");

    std::vector<skyroads::ProductAudioFrame> result;
    for (const std::size_t count : callback_partitions) {
        std::vector<skyroads::ProductAudioFrame> part(count);
        const std::size_t consumed = timeline.drain(part.data(), count);
        check(consumed == count,
              "prepared canonical SFX unexpectedly underruns");
        result.insert(result.end(), part.begin(), part.end());
    }
    return result;
}

void check_timeline_callback_independence(
    const skyroads::SfxArchive& archive) {
    const auto one = render_timed_sfx(archive, {5'333});
    const auto varied = render_timed_sfx(
        archive, {1, 127, 256, 1'333, 2'048, 1'568});
    check(one == varied,
          "timestamped SFX changed with callback partitioning");

    skyroads::ProductSfxTimeline empty(archive);
    std::array<skyroads::ProductAudioFrame, 64> host{};
    check(empty.drain(host.data(), host.size()) == 0 &&
              empty.generated_frames() == 0 &&
              empty.underrun_frames() == host.size(),
          "host callback advanced canonical SFX source state");

    skyroads::ProductSfxTimeline level_transition(archive);
    level_transition.advance_by(1);
    level_transition.begin_level();
    level_transition.advance_by(1);
    check(level_transition.logical_ticks() == 2 &&
              level_transition.generated_frames() == 2'666,
          "level transition reset the monotonic product audio timeline");

    skyroads::ProductSfxTimeline fast_smoke(archive);
    constexpr std::uint32_t buffered_ticks =
        skyroads::kProductSfxTimelineTicksPerSecond * 3u;
    fast_smoke.advance_by(buffered_ticks);
    check(fast_smoke.logical_ticks() == buffered_ticks &&
              fast_smoke.generated_frames() == 144'000u &&
              fast_smoke.queued_frames() == 144'000u,
          "fast smoke production exceeded the canonical SFX jitter buffer");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr
            << "usage: product_audio_mixer_test <asset-directory>\n";
        return 2;
    }
    try {
        const skyroads::SfxArchive archive =
            skyroads::decode_sfx_archive(
                read_file(
                    std::string(argv[1]) + "/SFX.SND"));
        check_conversion_contract();
        const auto digests = check_all_waveforms(archive);
        check_stop_restart_and_immutability(archive);
        check_order_capacity_and_rejections(archive);
        check_timeline_callback_independence(archive);

        // Distributions without SFX.SND (the 1992 beta) get a silent
        // stand-in that the product mixer must accept.
        const skyroads::SfxArchive silent = skyroads::silent_sfx_archive();
        check(silent.samples.size() == skyroads::kGameplaySfxCount,
              "silent SFX stand-in has five samples");
        bool all_silent = true;
        for (const auto& sample : silent.samples) {
            all_silent = all_silent && sample.unsigned_pcm.size() == 1 &&
                         sample.unsigned_pcm[0] == 0x80;
        }
        check(all_silent, "silent SFX stand-in holds only silence");
        skyroads::ProductAudioMixer silent_mixer(silent);
        (void)silent_mixer;

        if (failures != 0) {
            std::cerr << failures
                      << " product audio mixer test(s) failed\n";
            return 1;
        }
        std::cout
            << "PASS product-audio-mixer rate=48000 format=s16-stereo"
            << " frames=47796,30918,7761,4800,46620"
            << " digests=";
        for (std::size_t index = 0;
             index != digests.size(); ++index) {
            if (index != 0) std::cout << ',';
            std::cout << hex64(digests[index]);
        }
        std::cout
            << " queue=16 retrigger=exact"
            << " mutation_cases=9 detached=yes\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "product_audio_mixer_test: "
                  << error.what() << '\n';
        return 1;
    }
}
