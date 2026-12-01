#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "music_archive.hpp"
#include "music_sequencer.hpp"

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
    const std::streamoff end = input.tellg();
    if (end < 0) throw std::runtime_error("cannot size " + path);
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(end));
    if (!bytes.empty()) {
        input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!input) throw std::runtime_error("cannot read " + path);
    return bytes;
}

void write_file(
    const std::string& path, const std::vector<uint8_t>& bytes) {
    std::ofstream output(path, std::ios::binary);
    if (!output) throw std::runtime_error("cannot create " + path);
    if (!bytes.empty()) {
        output.write(
            reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!output) throw std::runtime_error("cannot write " + path);
}

void append_u16(std::vector<uint8_t>& output, uint16_t value) {
    output.push_back(static_cast<uint8_t>(value));
    output.push_back(static_cast<uint8_t>(value >> 8));
}

void append_u32(std::vector<uint8_t>& output, uint32_t value) {
    append_u16(output, static_cast<uint16_t>(value));
    append_u16(output, static_cast<uint16_t>(value >> 16));
}

skyroads::MusicCommand command(
    skyroads::MusicOpcode opcode,
    uint8_t channel, uint8_t argument,
    std::size_t word_index) {
    const uint16_t raw = static_cast<uint16_t>(
        static_cast<uint16_t>(opcode) |
        (static_cast<uint16_t>(channel) << 4) |
        (static_cast<uint16_t>(argument) << 8));
    return {raw, opcode, channel, argument, word_index};
}

skyroads::DecodedMusicSong directed_song() {
    skyroads::DecodedMusicSong song;
    song.archive_index = 99;
    song.instruments.resize(2);
    for (std::size_t index = 0; index < 16; ++index) {
        song.instruments[0].bytes[index] =
            static_cast<uint8_t>(index * 3u + 1u);
        song.instruments[1].bytes[index] =
            static_cast<uint8_t>(0x80u + index);
    }
    // Instrument zero is additive, so volume changes both operators.
    song.instruments[0].bytes[10] |= 1u;
    song.commands = {
        command(skyroads::MusicOpcode::LoopBegin, 0, 0, 0),
        command(skyroads::MusicOpcode::ChangeProgram, 0, 0, 1),
        command(skyroads::MusicOpcode::ChangeProgram, 7, 1, 2),
        command(skyroads::MusicOpcode::NoteOn, 0, 24, 3),
        command(skyroads::MusicOpcode::NoteOn, 6, 36, 4),
        command(skyroads::MusicOpcode::NoteOn, 7, 0, 5),
        command(skyroads::MusicOpcode::Volume, 0, 30, 6),
        command(skyroads::MusicOpcode::Event, 0, 0x5A, 7),
        command(skyroads::MusicOpcode::Delay, 0, 2, 8),
        command(skyroads::MusicOpcode::NoteOff, 0, 0, 9),
        command(skyroads::MusicOpcode::SongEnd, 0, 0, 10),
    };
    return song;
}

void test_directed_sequencer() {
    skyroads::MusicSequencer sequencer(directed_song());
    const skyroads::MusicTickResult first = sequencer.tick();
    check(
        first.commands_executed == 9 &&
            first.delay == 1 && first.event == 0x5A &&
            first.event_changed,
        "first directed tick must execute through Delay and decrement it");
    check(
        first.writes.size() == 30,
        "directed program/note/volume commands must emit 30 writes");
    check(
        first.writes[0] == skyroads::OplRegisterWrite{0xB0, 0} &&
            first.writes[1] ==
                skyroads::OplRegisterWrite{0x20, 1} &&
            first.writes[11] ==
                skyroads::OplRegisterWrite{0xC0, 31},
        "melodic program must note-off then write 11 instrument fields");
    check(
        first.writes[first.writes.size() - 2u].address == 0x43 &&
            first.writes.back().address == 0x40,
        "additive volume must change second then first operator");

    const skyroads::MusicTickResult second = sequencer.tick();
    check(
        second.commands_executed == 0 &&
            second.writes.empty() && second.delay == 0,
        "second directed tick must consume the remaining delay");
    const skyroads::MusicTickResult third = sequencer.tick();
    check(
        third.commands_executed == 10 &&
            third.writes.front() ==
                skyroads::OplRegisterWrite{0xB0, 0} &&
            third.event_changed,
        "third tick must note-off, loop, and replay immediate commands");

    skyroads::DecodedMusicSong runaway;
    runaway.instruments.resize(1);
    runaway.commands = {
        command(skyroads::MusicOpcode::SongEnd, 0, 0, 0),
    };
    skyroads::MusicSequencer bad(std::move(runaway));
    check_throws<skyroads::MusicSequencerError>(
        [&] { (void)bad.tick(20); },
        "zero-time SongEnd loop must hit the command budget");
}

std::vector<uint8_t> test_asset(
    const std::vector<uint8_t>& bytes) {
    static constexpr std::array<uint16_t, 10> kOffsets{{
        60, 1362, 2436, 3389, 4427,
        5610, 6974, 8225, 9521, 10779,
    }};
    static constexpr std::array<uint16_t, 10> kInstruments{{
        9, 7, 8, 9, 8, 8, 9, 8, 9, 8,
    }};
    static constexpr std::array<uint16_t, 10> kDecoded{{
        12318, 4756, 4614, 5504, 7506,
        7926, 7022, 4384, 5896, 5394,
    }};

    const skyroads::MusicArchive archive =
        skyroads::MusicArchive::parse(bytes);
    check(
        archive.song_count() == skyroads::kTargetMusicSongCount,
        "target archive must expose ten songs");

    std::size_t decoded_bytes = 0;
    std::size_t instrument_slots = 0;
    std::size_t command_words = 0;
    std::size_t opl_writes = 0;
    std::size_t events = 0;
    std::array<std::size_t, 8> opcode_histogram{};
    std::vector<uint8_t> trace;
    for (std::size_t index = 0;
         index < archive.song_count(); ++index) {
        const auto& entry = archive.entry(index);
        check(
            entry.offset == kOffsets[index] &&
                entry.instrument_count == kInstruments[index] &&
                entry.decoded_bytes == kDecoded[index] &&
                entry.widths.match_length_bits == 6 &&
                entry.widths.near_distance_bits == 10 &&
                entry.widths.far_distance_bits == 12,
            "song " + std::to_string(index) +
                " directory metadata must match");
        const skyroads::DecodedMusicSong song =
            archive.decode(index);
        decoded_bytes += song.decoded_bytes.size();
        instrument_slots += song.instruments.size();
        command_words += song.commands.size();
        for (const auto& item : song.commands) {
            ++opcode_histogram[
                static_cast<std::size_t>(item.opcode)];
        }

        skyroads::MusicSequencer sequencer(song);
        for (uint32_t tick = 0; tick < 4096; ++tick) {
            const skyroads::MusicTickResult result =
                sequencer.tick();
            opl_writes += result.writes.size();
            if (result.event_changed) ++events;
            trace.push_back(static_cast<uint8_t>(index));
            append_u32(trace, tick);
            append_u16(
                trace,
                static_cast<uint16_t>(result.commands_executed));
            trace.push_back(result.delay);
            trace.push_back(result.event);
            trace.push_back(
                static_cast<uint8_t>(
                    result.event_changed ? 1u : 0u));
            append_u16(
                trace,
                static_cast<uint16_t>(result.command_cursor));
            append_u16(
                trace,
                static_cast<uint16_t>(result.loop_cursor));
            append_u16(
                trace,
                static_cast<uint16_t>(result.writes.size()));
            for (const auto& write : result.writes) {
                trace.push_back(write.address);
                trace.push_back(write.value);
            }
        }
    }
    check(
        decoded_bytes == 65320u,
        "target songs must decode to 65,320 bytes");

    std::cout
        << "INFO music-asset decoded_bytes=" << decoded_bytes
        << " instruments=" << instrument_slots
        << " commands=" << command_words
        << " opl_writes_4096=" << opl_writes
        << " events_4096=" << events
        << " histogram=";
    for (std::size_t index = 0;
         index < opcode_histogram.size(); ++index) {
        if (index != 0) std::cout << ',';
        std::cout << opcode_histogram[index];
    }
    std::cout << '\n';
    return trace;
}

void test_archive_failures(const std::vector<uint8_t>& asset) {
    check_throws<skyroads::MusicArchiveError>(
        [] {
            (void)skyroads::MusicArchive::parse(
                std::vector<uint8_t>{});
        },
        "empty archive must fail");
    check_throws<skyroads::MusicArchiveError>(
        [] {
            (void)skyroads::MusicArchive::parse(
                skyroads::ByteView(nullptr, 1));
        },
        "non-empty null archive must fail");

    const std::array<std::pair<std::size_t, uint8_t>, 6> mutations{{
        {0, 0x01},   // misaligned first offset
        {7, 0xFA},   // second offset outside the file
        {8, 0x07},   // zero second-song instrument count
        {10, 0x01},  // odd second-song decoded size
        {60, 0x06},  // invalid first codec width
        {63, 0x80},  // damage first compressed payload
    }};
    for (const auto& mutation : mutations) {
        std::vector<uint8_t> bytes = asset;
        bytes[mutation.first] ^= mutation.second;
        check_throws<skyroads::MusicArchiveError>(
            [&] {
                (void)skyroads::MusicArchive::parse(
                    std::move(bytes));
            },
            "archive mutation at byte " +
                std::to_string(mutation.first) + " must fail");
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) {
        std::cerr
            << "usage: music_archive_test MUZAX.LZS [trace.bin]\n";
        return 2;
    }
    try {
        const std::vector<uint8_t> asset = read_file(argv[1]);
        test_archive_failures(asset);
        test_directed_sequencer();
        const std::vector<uint8_t> trace = test_asset(asset);
        if (argc == 3) write_file(argv[2], trace);
    } catch (const std::exception& error) {
        std::cerr << "FAIL: unexpected exception: "
                  << error.what() << '\n';
        return 1;
    }
    if (failures != 0) {
        std::cerr << failures << " music test(s) failed\n";
        return 1;
    }
    std::cout
        << "PASS music-archive songs=10 ticks=40960 "
           "negative_cases=9 detached=yes renderer=no\n";
    return 0;
}
