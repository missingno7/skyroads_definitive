#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "gameplay_audio.hpp"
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

uint64_t archive_digest(const skyroads::SfxArchive& archive) {
    Fnv1a64 hash;
    hash.u64(archive.samples.size());
    for (const auto& sample : archive.samples) {
        hash.u16(sample.file_offset);
        hash.u16(sample.end_offset);
        hash.byte(sample.time_constant);
        hash.u32(sample.sample_rate_hz());
        hash.u64(sample.unsigned_pcm.size());
        for (uint8_t byte : sample.unsigned_pcm) hash.byte(byte);
    }
    return hash.value();
}

uint64_t speaker_digest() {
    Fnv1a64 hash;
    for (uint16_t selector = 0;
         selector != skyroads::kGameplaySfxCount; ++selector) {
        const auto sequence = skyroads::speaker_sequence(
            static_cast<skyroads::SfxEvent>(selector));
        hash.u64(sequence.size);
        for (std::size_t index = 0; index != sequence.size; ++index) {
            hash.u16(sequence.words[index]);
        }
    }
    return hash.value();
}

template <typename Callback>
void expect_archive_error(
    Callback callback, const std::string& name) {
    try {
        callback();
        check(false, name + " must fail");
    } catch (const skyroads::SfxArchiveError&) {
    }
}

void negative_archive_cases(const std::vector<uint8_t>& original) {
    expect_archive_error(
        [] {
            skyroads::decode_sfx_archive(
                skyroads::ByteView(nullptr, 1));
        },
        "null input");
    expect_archive_error(
        [] {
            skyroads::decode_sfx_archive(
                std::vector<uint8_t>{0, 0, 0});
        },
        "short input");
    {
        auto corrupt = original;
        corrupt[0] = 3;
        corrupt[1] = 0;
        expect_archive_error(
            [&] { skyroads::decode_sfx_archive(corrupt); },
            "odd table size");
    }
    {
        auto corrupt = original;
        corrupt[0] = 14;
        corrupt[1] = 0;
        expect_archive_error(
            [&] { skyroads::decode_sfx_archive(corrupt); },
            "first offset disagrees with table");
    }
    {
        auto corrupt = original;
        corrupt[2] = corrupt[0];
        corrupt[3] = corrupt[1];
        expect_archive_error(
            [&] { skyroads::decode_sfx_archive(corrupt); },
            "duplicate offset");
    }
    {
        auto corrupt = original;
        corrupt[2] = 10;
        corrupt[3] = 0;
        expect_archive_error(
            [&] { skyroads::decode_sfx_archive(corrupt); },
            "descending offset");
    }
    {
        auto corrupt = original;
        corrupt[10] = 0;
        corrupt[11] = 0;
        expect_archive_error(
            [&] { skyroads::decode_sfx_archive(corrupt); },
            "final offset differs from length");
    }
    {
        const std::vector<uint8_t> no_pcm{
            4, 0, 5, 0, 0x83,
        };
        expect_archive_error(
            [&] { skyroads::decode_sfx_archive(no_pcm); },
            "sample without PCM");
    }
}

void check_archive(const skyroads::SfxArchive& archive) {
    constexpr std::array<uint16_t, 6> kOffsets{{
        12, 3996, 9150, 17235, 18036, 25807,
    }};
    constexpr std::array<uint8_t, 5> kTimeConstants{{
        6, 131, 236, 131, 131,
    }};
    constexpr std::array<uint32_t, 5> kRates{{
        4000, 8000, 50000, 8000, 8000,
    }};
    constexpr std::array<std::size_t, 5> kLengths{{
        3983, 5153, 8084, 800, 7770,
    }};

    check(archive.offsets.size() == kOffsets.size(),
          "offset count");
    check(archive.samples.size() == skyroads::kGameplaySfxCount,
          "sample count");
    for (std::size_t index = 0;
         index != archive.offsets.size() &&
         index != kOffsets.size(); ++index) {
        check(
            archive.offsets[index] == kOffsets[index],
            "offset " + std::to_string(index));
    }
    for (std::size_t index = 0;
         index != archive.samples.size(); ++index) {
        const auto& sample = archive.samples[index];
        check(
            sample.time_constant == kTimeConstants[index],
            "time constant " + std::to_string(index));
        check(
            sample.sample_rate_hz() == kRates[index],
            "sample rate " + std::to_string(index));
        check(
            sample.unsigned_pcm.size() == kLengths[index],
            "PCM length " + std::to_string(index));
    }
    check(
        archive.sample(skyroads::SfxEvent::Explosion)
                .unsigned_pcm.front() == 0x7D,
        "explosion first PCM byte");
    check(
        archive.sample(skyroads::SfxEvent::Supplies)
                .unsigned_pcm.back() == 0x82,
        "supplies last PCM byte");
}

void check_sampled_dispatch(const skyroads::SfxArchive& archive) {
    skyroads::GameplayAudio audio(archive);
    audio.set_backend(skyroads::GameplayAudioBackend::SoundBlaster);
    constexpr std::array<uint16_t, 5> kTimes{{
        0, 1, 0x7FFF, 0xFFF8, 0xFFFF,
    }};
    for (uint16_t selector = 0;
         selector != skyroads::kGameplaySfxCount; ++selector) {
        const auto event =
            static_cast<skyroads::SfxEvent>(selector);
        const auto tape = audio.dispatch(event, kTimes[selector]);
        const auto& sample = archive.sample(event);
        check(tape.count == 2, "sampled command count");
        check(
            tape[0].kind ==
                skyroads::GameplayAudioCommandKind::StopSample,
            "sampled stop command");
        check(
            tape[1] == skyroads::GameplayAudioCommand{
                skyroads::GameplayAudioCommandKind::PlaySample,
                event,
                sample.time_constant,
                sample.sample_rate_hz(),
                sample.unsigned_pcm.size(),
            },
            "sampled play command");
        check(
            audio.sound_started_at() == kTimes[selector],
            "sampled start time");
    }

    audio.dispatch(skyroads::SfxEvent::Explosion, 100);
    check(audio.sound_fx_playing(100), "SB active at start");
    check(audio.sound_fx_playing(107), "SB active at tick seven");
    check(!audio.sound_fx_playing(108), "SB inactive at tick eight");

    // The target performs ordinary wrapped uint16_t addition/comparison.
    audio.dispatch(skyroads::SfxEvent::Explosion, 0xFFF8);
    check(
        !audio.sound_fx_playing(0xFFF8),
        "SB wrapped deadline preserves target comparison");

    audio.begin_level();
    check(
        !audio.sound_fx_playing(0),
        "new level resets sampled busy state at its reset clock");
    audio.dispatch(skyroads::SfxEvent::Bounce, 0);
    check(
        audio.sound_fx_playing(0),
        "new level can immediately start its first bounce");
}

void check_silence(const skyroads::SfxArchive& archive) {
    skyroads::GameplayAudio audio(archive);
    audio.set_silence(true);
    const auto tape =
        audio.dispatch(skyroads::SfxEvent::FuelOut, 77);
    check(tape.count == 0, "silence emits no command");
    check(audio.sound_started_at() == 77,
          "silence still records start time");
    check(audio.sound_fx_playing(77),
          "SB playing predicate ignores silence");
}

void check_speaker_dispatch_and_timer(
    const skyroads::SfxArchive& archive) {
    skyroads::GameplayAudio audio(archive);
    audio.set_backend(skyroads::GameplayAudioBackend::PcSpeaker);
    audio.set_time(10);
    audio.set_timer_counter(0);
    const auto tape =
        audio.dispatch(skyroads::SfxEvent::Bounce, 10);
    check(tape.count == 1, "speaker command count");
    check(
        tape[0].kind ==
            skyroads::GameplayAudioCommandKind::EnableSpeaker,
        "speaker gate command");
    check(audio.speaker_gate_enabled(), "speaker gate state");
    check(audio.sound_fx_playing(10), "speaker starts active");

    const auto first = audio.timer_interrupt();
    check(first.counter_before == 0, "first timer counter before");
    check(first.counter_after == 9, "first timer counter reset");
    check(first.nonvolatile_tick, "first nonvolatile tick");
    check(first.chain_bios_timer, "first timer chains BIOS");
    check(first.sequence_word == 4000, "first speaker word");
    check(first.programmed_divisor == 4002,
          "first PIT divisor includes +2");
    check(first.speaker_audible, "first tone audible");
    check(audio.time() == 11, "first timer increments Time");
    check(audio.speaker_cursor() == 1,
          "first tone advances pointer");

    unsigned nonvolatile = 1;
    unsigned bios_chains = 1;
    std::vector<uint16_t> programmed{first.programmed_divisor};
    for (unsigned irq = 1; irq != 15; ++irq) {
        const auto result = audio.timer_interrupt();
        nonvolatile += result.nonvolatile_tick ? 1u : 0u;
        bios_chains += result.chain_bios_timer ? 1u : 0u;
        if (result.program_speaker) {
            programmed.push_back(result.programmed_divisor);
        }
    }
    check(nonvolatile == 3, "15 IRQs contain three logical ticks");
    check(bios_chains == 2, "15 IRQs contain two BIOS chains");
    check(
        programmed == std::vector<uint16_t>{4002, 1702, 2},
        "speaker divisor stream");
    check(!audio.sound_fx_playing(audio.time()),
          "speaker terminator is inactive");
    check(audio.speaker_cursor() == 2,
          "terminator does not advance pointer");

    // Repeated logical ticks continue to program divisor two while the
    // pointer remains on the zero terminator.
    while (audio.timer_counter() != 5) {
        (void)audio.timer_interrupt();
    }
    const auto terminator_again = audio.timer_interrupt();
    check(
        terminator_again.sequence_word == 0 &&
        terminator_again.programmed_divisor == 2 &&
        audio.speaker_cursor() == 2,
        "speaker zero terminator remains selected");
}

void check_speaker_sequences_and_mutant(
    const skyroads::SfxArchive& archive) {
    skyroads::GameplayAudio audio(archive);
    audio.set_backend(skyroads::GameplayAudioBackend::PcSpeaker);

    std::size_t words = 0;
    bool mutation_caught = false;
    for (uint16_t selector = 0;
         selector != skyroads::kGameplaySfxCount; ++selector) {
        const auto event =
            static_cast<skyroads::SfxEvent>(selector);
        const auto sequence = skyroads::speaker_sequence(event);
        check(sequence.size >= 2, "speaker sequence length");
        check(sequence.words[sequence.size - 1] == 0,
              "speaker sequence terminator");
        words += sequence.size;

        audio.dispatch(event, 0);
        audio.set_timer_counter(5);
        const auto tick = audio.timer_interrupt();
        const uint16_t mutant_without_target_add =
            tick.sequence_word;
        if (mutant_without_target_add !=
            tick.programmed_divisor) {
            mutation_caught = true;
        }
    }
    check(words == 32, "speaker sequence word count");
    check(
        mutation_caught,
        "missing PIT +2 mutation must be detected");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr
            << "usage: gameplay_audio_test <asset-directory>\n";
        return 2;
    }
    try {
        const std::vector<uint8_t> bytes =
            read_file(std::string(argv[1]) + "/SFX.SND");
        const skyroads::SfxArchive archive =
            skyroads::decode_sfx_archive(bytes);
        check_archive(archive);
        negative_archive_cases(bytes);
        check_sampled_dispatch(archive);
        check_silence(archive);
        check_speaker_dispatch_and_timer(archive);
        check_speaker_sequences_and_mutant(archive);

        const uint64_t sfx_digest = archive_digest(archive);
        const uint64_t tones_digest = speaker_digest();
        constexpr uint64_t kExpectedSfxDigest =
            UINT64_C(0x77f1af36cfd4321b);
        constexpr uint64_t kExpectedTonesDigest =
            UINT64_C(0x32f1c7f42c8ddec7);
        check(
            sfx_digest == kExpectedSfxDigest,
            "SFX decoded digest differs: " +
                hex64(sfx_digest));
        check(
            tones_digest == kExpectedTonesDigest,
            "speaker sequence digest differs: " +
                hex64(tones_digest));

        if (failures != 0) {
            std::cerr << failures
                      << " gameplay audio test(s) failed\n";
            return 1;
        }
        std::cout
            << "PASS gameplay-audio samples="
            << archive.samples.size()
            << " pcm_bytes=25790"
            << " sfx_digest=" << hex64(sfx_digest)
            << " speaker_words=32"
            << " speaker_digest=" << hex64(tones_digest)
            << " negative_cases=8"
            << " mutation_caught=yes detached=yes\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "gameplay_audio_test: "
                  << error.what() << '\n';
        return 1;
    }
}
