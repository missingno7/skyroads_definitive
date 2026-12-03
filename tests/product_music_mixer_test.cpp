#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <new>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "gameplay_audio.hpp"
#include "music_archive.hpp"
#include "music_sequencer.hpp"
#include "product_audio_mixer.hpp"
#include "product_music_mixer.hpp"
#include "sfx_archive.hpp"

namespace {

std::atomic<uint64_t> allocations{0};

} // namespace

// These replace the global operators to count allocations. GCC, seeing one
// inlined beside a library call to the other, reports malloc/free as a
// mismatched pair; they are a matched one.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

void* operator new(std::size_t size) {
    allocations.fetch_add(1, std::memory_order_relaxed);
    if (void* memory = std::malloc(size)) return memory;
    throw std::bad_alloc();
}

void* operator new[](std::size_t size) {
    allocations.fetch_add(1, std::memory_order_relaxed);
    if (void* memory = std::malloc(size)) return memory;
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept {
    std::free(memory);
}

void operator delete[](void* memory) noexcept {
    std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept {
    std::free(memory);
}

void operator delete[](void* memory, std::size_t) noexcept {
    std::free(memory);
}

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

template <typename Exception, typename Action>
void check_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const Exception&) {
        return;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << message
                  << " (wrong exception: " << error.what() << ")\n";
        ++failures;
        return;
    }
    std::cerr << "FAIL: " << message << " (no exception)\n";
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

    void u64(uint64_t value) {
        for (unsigned shift = 0; shift != 64; shift += 8) {
            byte(static_cast<uint8_t>(value >> shift));
        }
    }

    uint64_t value() const { return value_; }

private:
    uint64_t value_ = UINT64_C(14695981039346656037);
};

std::string hex64(uint64_t value) {
    std::ostringstream output;
    output << std::hex << std::setfill('0')
           << std::setw(16) << value;
    return output.str();
}

uint64_t frame_digest(
    const std::vector<skyroads::ProductAudioFrame>& frames) {
    Fnv1a64 hash;
    hash.u64(frames.size());
    for (const auto& frame : frames) {
        hash.u16(static_cast<uint16_t>(frame.left));
        hash.u16(static_cast<uint16_t>(frame.right));
    }
    return hash.value();
}

uint64_t expected_register_digest(
    const skyroads::DecodedMusicSong& song,
    uint64_t ticks,
    uint64_t& write_count) {
    skyroads::MusicSequencer sequencer(song);
    Fnv1a64 hash;
    write_count = 0;
    for (uint64_t tick = 0; tick != ticks; ++tick) {
        const skyroads::MusicTickState state =
            sequencer.tick_to(
                [&hash, &write_count](
                    uint8_t address, uint8_t value) {
                    hash.byte(address);
                    hash.byte(value);
                    ++write_count;
                },
                skyroads::kProductMusicImmediateCommandBudget);
        check(
            state.command_cursor <= song.commands.size(),
            "allocation-free sequencer cursor stays bounded");
    }
    return hash.value();
}

uint64_t expected_ticks_for_frames(uint64_t frame_count) {
    if (frame_count == 0) return 0;
    return 1u +
        ((frame_count - 1u) *
         skyroads::kProductMusicTickRateHz) /
            skyroads::kProductAudioSampleRateHz;
}

skyroads::GameplayAudioCommandTape sampled_tape(
    const skyroads::SfxArchive& archive,
    skyroads::SfxEvent event) {
    skyroads::GameplayAudio audio(archive);
    audio.set_backend(
        skyroads::GameplayAudioBackend::SoundBlaster);
    return audio.dispatch(event, 0);
}

void check_pcm_and_registers(
    const skyroads::MusicArchive& archive,
    std::vector<uint64_t>& pcm_digests,
    std::vector<uint64_t>& register_digests,
    std::vector<uint64_t>& register_counts) {
    constexpr std::size_t kFrames = 48'000;
    constexpr std::array<uint64_t, 10> kExpectedPcm{{
        UINT64_C(0x5176d1676d6d2d04),
        UINT64_C(0x1ffc37f62c5dd8b4),
        UINT64_C(0x30613b8f0759c994),
        UINT64_C(0xa9e5fe3054533dbc),
        UINT64_C(0xc8c465f0bc6e41d0),
        UINT64_C(0x58187807b046f518),
        UINT64_C(0xa078b7148bb0afc0),
        UINT64_C(0x3dcaecb5fa0a658c),
        UINT64_C(0x483dad105b9e52e4),
        UINT64_C(0xbd09ac35c3c121ec),
    }};
    constexpr std::array<uint64_t, 10> kExpectedRegisters{{
        UINT64_C(0x70a062edc06e46f7),
        UINT64_C(0x01a80966c56bd9c9),
        UINT64_C(0x8b69e391cd9e679e),
        UINT64_C(0xb76347e0b3ef90d3),
        UINT64_C(0x84c10982a727c6fd),
        UINT64_C(0x5edb40bc2b3096a7),
        UINT64_C(0x1cea08f066ef47b9),
        UINT64_C(0x9ec2c1d916d56868),
        UINT64_C(0x4119d53aee76e130),
        UINT64_C(0x20e7614a87877e65),
    }};
    constexpr std::array<uint64_t, 10> kExpectedRegisterCounts{{
        18, 74, 126, 164, 79, 197, 176, 132, 112, 156,
    }};

    skyroads::ProductMusicMixer mixer(archive);
    for (std::size_t song = 0;
         song != archive.song_count(); ++song) {
        check(
            mixer.start_song(song) ==
                skyroads::ProductMusicSubmitResult::Accepted,
            "song start accepted " + std::to_string(song));
        std::vector<skyroads::ProductAudioFrame> frames(
            kFrames, {123, -456});
        const uint64_t before =
            allocations.load(std::memory_order_relaxed);
        const std::size_t active =
            mixer.render(frames.data(), frames.size());
        const uint64_t after =
            allocations.load(std::memory_order_relaxed);
        check(
            before == after,
            "music callback allocates nothing " +
                std::to_string(song));
        check(
            active == frames.size() &&
                mixer.active() && !mixer.faulted(),
            "song remains active " + std::to_string(song));
        check(
            std::all_of(
                frames.begin(), frames.end(),
                [](const skyroads::ProductAudioFrame& frame) {
                    return frame.left == frame.right;
                }),
            "music is centered mono " + std::to_string(song));

        const uint64_t expected_ticks =
            expected_ticks_for_frames(frames.size());
        check(
            mixer.sequencer_ticks() == expected_ticks,
            "180 Hz tick count " + std::to_string(song));

        uint64_t expected_writes = 0;
        const uint64_t expected_registers =
            expected_register_digest(
                archive.decode(song),
                expected_ticks,
                expected_writes);
        check(
            mixer.register_write_count() == expected_writes &&
                mixer.register_write_digest() ==
                    expected_registers,
            "register stream matches MusicSequencer " +
                std::to_string(song));

        pcm_digests[song] = frame_digest(frames);
        register_digests[song] =
            mixer.register_write_digest();
        register_counts[song] =
            mixer.register_write_count();
        if (archive.song_count() == skyroads::kDemoMusicSongCount) {
            check(
                pcm_digests[song] == kExpectedPcm[song],
                "PCM digest " + std::to_string(song) +
                    " differs: " + hex64(pcm_digests[song]));
            check(
                register_digests[song] ==
                    kExpectedRegisters[song],
                "register digest " + std::to_string(song) +
                    " differs: " +
                    hex64(register_digests[song]));
            check(
                register_counts[song] ==
                    kExpectedRegisterCounts[song],
                "register count " + std::to_string(song));
        }
    }
}

void check_rational_cadence_and_restart(
    const skyroads::MusicArchive& archive) {
    constexpr std::size_t kFrames = 48'001;
    std::vector<skyroads::ProductAudioFrame> contiguous(kFrames);
    std::vector<skyroads::ProductAudioFrame> partitioned(kFrames);

    skyroads::ProductMusicMixer first(archive);
    check(
        first.start_song(3) ==
            skyroads::ProductMusicSubmitResult::Accepted,
        "contiguous cadence start");
    check(
        first.render(contiguous.data(), contiguous.size()) ==
            contiguous.size(),
        "contiguous cadence render");
    check(
        first.sequencer_ticks() == 181,
        "48,001 frames contain 181 immediate-first ticks");

    skyroads::ProductMusicMixer second(archive);
    check(
        second.start_song(3) ==
            skyroads::ProductMusicSubmitResult::Accepted,
        "partitioned cadence start");
    constexpr std::array<std::size_t, 7> kBlocks{{
        1, 2, 263, 5, 997, 64, 4'093,
    }};
    std::size_t cursor = 0;
    std::size_t block_index = 0;
    while (cursor != partitioned.size()) {
        const std::size_t remaining =
            partitioned.size() - cursor;
        const std::size_t requested =
            kBlocks[block_index++ % kBlocks.size()];
        const std::size_t count =
            requested < remaining ? requested : remaining;
        check(
            second.render(
                partitioned.data() + cursor, count) == count,
            "partitioned cadence render");
        cursor += count;
    }
    check(
        partitioned == contiguous,
        "non-divisible block partition leaves PCM unchanged");
    check(
        second.sequencer_ticks() == first.sequencer_ticks() &&
            second.register_write_count() ==
                first.register_write_count() &&
            second.register_write_digest() ==
                first.register_write_digest() &&
            second.cadence_phase() == first.cadence_phase(),
        "non-divisible block partition leaves cadence/register state");

    const uint64_t frames_before_duplicate = first.playback_frames();
    const uint64_t ticks_before_duplicate = first.sequencer_ticks();
    const uint64_t writes_before_duplicate =
        first.register_write_count();
    check(
        first.start_song(3) ==
            skyroads::ProductMusicSubmitResult::Accepted &&
            first.pending_commands() == 0,
        "same-song request is accepted without a restart command");
    std::array<skyroads::ProductAudioFrame, 19> continued{};
    check(
        first.render(continued.data(), continued.size()) ==
            continued.size() &&
            first.playback_frames() ==
                frames_before_duplicate + continued.size() &&
            first.sequencer_ticks() >= ticks_before_duplicate &&
            first.register_write_count() >= writes_before_duplicate,
        "same-song request preserves active playback state");
    check(
        first.start_song(4) ==
            skyroads::ProductMusicSubmitResult::Accepted,
        "different-song restart accepted");
    std::vector<skyroads::ProductAudioFrame> restarted(kFrames);
    check(
        first.render(restarted.data(), restarted.size()) ==
            restarted.size(),
        "different-song request resets playback");
    check(
        first.stop() ==
            skyroads::ProductMusicSubmitResult::Accepted,
        "music stop accepted");
    std::array<skyroads::ProductAudioFrame, 19> silence;
    silence.fill({1, -1});
    check(
        first.render(silence.data(), silence.size()) == 0 &&
            std::all_of(
                silence.begin(), silence.end(),
                [](const skyroads::ProductAudioFrame& frame) {
                    return frame ==
                        skyroads::ProductAudioFrame{};
                }),
        "music stop is immediate silence");
}

void check_music_queue_bounds(
    const skyroads::MusicArchive& archive) {
    skyroads::ProductMusicMixer mixer(archive);
    check(
        mixer.start_song(archive.song_count()) ==
            skyroads::ProductMusicSubmitResult::InvalidSong,
        "out-of-range song rejected");
    for (std::size_t index = 0;
         index != skyroads::kProductMusicCommandCapacity;
         ++index) {
        check(
            mixer.stop() ==
                skyroads::ProductMusicSubmitResult::Accepted,
            "music queue fill " + std::to_string(index));
    }
    check(
        mixer.pending_commands() ==
            skyroads::kProductMusicCommandCapacity,
        "music queue reports full capacity");
    check(
        mixer.start_song(0) ==
            skyroads::ProductMusicSubmitResult::QueueFull,
        "music queue rejects seventeenth command");
    skyroads::ProductAudioFrame frame{1, -1};
    check(
        mixer.render(&frame, 1) == 0 &&
            frame == skyroads::ProductAudioFrame{} &&
            mixer.pending_commands() == 0,
        "music callback drains bounded FIFO");
    check_throws<std::invalid_argument>(
        [&] { (void)mixer.render(nullptr, 1); },
        "music rejects null nonempty output");
    check(
        mixer.render(nullptr, 0) == 0,
        "music accepts null empty output");
}

void check_equal_power_spatial_sfx(
    const skyroads::SfxArchive& archive) {
    const auto left =
        skyroads::product_equal_power_sfx_gains(-32'767);
    const auto center =
        skyroads::product_equal_power_sfx_gains(0);
    const auto right =
        skyroads::product_equal_power_sfx_gains(32'767);
    check(
        left.left_q15 == 32'768 &&
            left.right_q15 == 0 &&
            right.left_q15 == 0 &&
            right.right_q15 == 32'768,
        "equal-power endpoints are exact");
    check(
        center.left_q15 == center.right_q15 &&
            center.left_q15 == 23'170,
        "equal-power center is symmetric");

    for (int32_t pan = -32'767;
         pan <= 32'767; pan += 257) {
        const auto gains =
            skyroads::product_equal_power_sfx_gains(pan);
        const int64_t power =
            static_cast<int64_t>(gains.left_q15) *
                gains.left_q15 +
            static_cast<int64_t>(gains.right_q15) *
                gains.right_q15;
        const int64_t difference =
            power >= (INT64_C(1) << 30)
                ? power - (INT64_C(1) << 30)
                : (INT64_C(1) << 30) - power;
        check(
            difference <= 65'536,
            "equal-power integer invariant at pan " +
                std::to_string(pan));
    }
    check_throws<std::out_of_range>(
        [] {
            (void)skyroads::product_equal_power_sfx_gains(
                -32'768);
        },
        "reserved negative pan rejected");

    const auto tape =
        sampled_tape(archive, skyroads::SfxEvent::Bounce);
    const auto tape_before = tape;
    const int16_t source =
        skyroads::product_pcm_u8_to_s16(
            archive.sample(skyroads::SfxEvent::Bounce)
                .unsigned_pcm.front());
    check(source != 0, "spatial fixture begins with audible PCM");
    const std::array<
        skyroads::ProductSfxPlaybackOptions, 3> options{{
        {
            skyroads::ProductSfxSpatialMode::EqualPowerStereo,
            -32'767,
        },
        {
            skyroads::ProductSfxSpatialMode::EqualPowerStereo,
            0,
        },
        {
            skyroads::ProductSfxSpatialMode::EqualPowerStereo,
            32'767,
        },
    }};
    const std::array<skyroads::ProductAudioFrame, 3> expected{{
        {source, 0},
        {
            skyroads::product_scale_s16_q15(source, 23'170),
            skyroads::product_scale_s16_q15(source, 23'170),
        },
        {0, source},
    }};
    for (std::size_t index = 0;
         index != options.size(); ++index) {
        skyroads::ProductAudioMixer mixer(archive);
        check(
            mixer.submit(tape, options[index]) ==
                skyroads::ProductAudioSubmitResult::Accepted,
            "spatial SFX submit " + std::to_string(index));
        skyroads::ProductAudioFrame frame{};
        check(
            mixer.render(&frame, 1) == 1 &&
                frame == expected[index],
            "spatial SFX frame " + std::to_string(index));
        check(
            tape.count == tape_before.count &&
                tape.commands == tape_before.commands,
            "spatial rendering leaves target command tape unchanged");
    }

    skyroads::ProductAudioMixer invalid(archive);
    check(
        invalid.submit(
            tape,
            {
                skyroads::ProductSfxSpatialMode::
                    EqualPowerStereo,
                -32'768,
            }) ==
            skyroads::ProductAudioSubmitResult::
                InvalidSpatialOptions,
        "invalid spatial pan queues nothing");
    check(
        invalid.submit(
            tape,
            {
                skyroads::ProductSfxSpatialMode::
                    FaithfulCentered,
                1,
            }) ==
            skyroads::ProductAudioSubmitResult::
                InvalidSpatialOptions,
        "faithful mode rejects hidden pan");
}

void check_saturating_final_mix(
    const skyroads::SfxArchive& sfx_archive,
    const skyroads::MusicArchive& music_archive) {
    check(
        skyroads::product_saturating_add_s16(30'000, 10'000) ==
                32'767 &&
            skyroads::product_saturating_add_s16(
                -30'000, -10'000) == -32'768 &&
            skyroads::product_saturating_add_s16(
                -12'000, 7'000) == -5'000,
        "signed-16 saturating addition boundaries");

    const auto tape =
        sampled_tape(sfx_archive, skyroads::SfxEvent::Explosion);
    constexpr std::size_t kFrames = 16'384;
    std::vector<skyroads::ProductAudioFrame> expected_sfx(kFrames);
    std::vector<skyroads::ProductAudioFrame> expected_music(kFrames);
    std::vector<skyroads::ProductAudioFrame> actual(kFrames);

    skyroads::ProductAudioMixer sfx(sfx_archive);
    skyroads::ProductMusicMixer music(music_archive);
    check(
        sfx.submit(tape) ==
                skyroads::ProductAudioSubmitResult::Accepted &&
            music.start_song(0) ==
                skyroads::ProductMusicSubmitResult::Accepted,
        "independent final-mix references start");
    (void)sfx.render(expected_sfx.data(), expected_sfx.size());
    (void)music.render(
        expected_music.data(), expected_music.size());

    skyroads::ProductAudibleMixer combined(
        sfx_archive, music_archive);
    check(
        combined.submit_sfx(tape) ==
                skyroads::ProductAudioSubmitResult::Accepted &&
            combined.start_song(0) ==
                skyroads::ProductMusicSubmitResult::Accepted,
        "combined sources start");
    const uint64_t before =
        allocations.load(std::memory_order_relaxed);
    const skyroads::ProductAudibleRenderResult rendered =
        combined.render(actual.data(), actual.size());
    const uint64_t after =
        allocations.load(std::memory_order_relaxed);
    check(
        before == after,
        "combined callback allocates nothing");
    check(
        rendered.sfx_frames == actual.size() &&
            rendered.music_frames == actual.size(),
        "combined render reports both active sources");

    std::size_t saturated = 0;
    for (std::size_t index = 0;
         index != actual.size(); ++index) {
        const skyroads::ProductAudioFrame expected{
            skyroads::product_saturating_add_s16(
                expected_sfx[index].left,
                expected_music[index].left),
            skyroads::product_saturating_add_s16(
                expected_sfx[index].right,
                expected_music[index].right),
        };
        check(
            actual[index] == expected,
            "combined saturated sample " +
                std::to_string(index));
        if (expected.left == 32'767 ||
            expected.left == -32'768 ||
            expected.right == 32'767 ||
            expected.right == -32'768) {
            ++saturated;
        }
    }
    check(
        saturated != 0,
        "real SFX+music overlap exercises saturation");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr
            << "usage: product_music_mixer_test <asset-directory>\n";
        return 2;
    }
    try {
        const std::string root = argv[1];
        const skyroads::MusicArchive music =
            skyroads::MusicArchive::parse(
                read_file(root + "/MUZAX.LZS"));
        const skyroads::SfxArchive sfx =
            skyroads::decode_sfx_archive(
                read_file(root + "/SFX.SND"));

        std::vector<uint64_t> pcm_digests(music.song_count());
        std::vector<uint64_t> register_digests(music.song_count());
        std::vector<uint64_t> register_counts(music.song_count());
        check_pcm_and_registers(
            music, pcm_digests,
            register_digests, register_counts);
        check_rational_cadence_and_restart(music);
        check_music_queue_bounds(music);
        check_equal_power_spatial_sfx(sfx);
        check_saturating_final_mix(sfx, music);

        if (failures != 0) {
            std::cerr << failures
                      << " product music mixer test(s) failed\n";
            return 1;
        }
        std::cout
            << "PASS product-music-mixer"
            << " rate=48000 tick_hz=180 songs="
            << music.song_count()
            << " pcm_1s=";
        for (std::size_t index = 0;
             index != pcm_digests.size(); ++index) {
            if (index != 0) std::cout << ',';
            std::cout << hex64(pcm_digests[index]);
        }
        std::cout << " register_1s=";
        for (std::size_t index = 0;
             index != register_digests.size(); ++index) {
            if (index != 0) std::cout << ',';
            std::cout << hex64(register_digests[index]);
        }
        std::cout << " writes_1s=";
        for (std::size_t index = 0;
             index != register_counts.size(); ++index) {
            if (index != 0) std::cout << ',';
            std::cout << register_counts[index];
        }
        std::cout
            << " cadence_48001=181"
            << " sfx_spatial=equal-power-q15"
            << " final_mix=saturating"
            << " callback_allocations=0"
            << " detached=yes\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "product_music_mixer_test: "
                  << error.what() << '\n';
        return 1;
    }
}
