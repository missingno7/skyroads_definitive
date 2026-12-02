// Detached reader for the product-owned MUZAX.LZS archive.
//
// A six-byte directory entry contains packed offset, instrument-slot count,
// and decoded byte count.  Each packed record begins with the three SkyRoads
// LZS widths.  Decoded data is a sequence of 16-byte instrument slots followed
// by little-endian command words.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "lzs_decoder.hpp"

namespace skyroads {

inline constexpr std::size_t kMusicDirectoryEntryBytes = 6;
inline constexpr std::size_t kMusicCodecHeaderBytes = 3;
inline constexpr std::size_t kMusicInstrumentSlotBytes = 16;
inline constexpr std::size_t kMusicInstrumentUsedBytes = 11;
// The shipped demo stores songs 0..9.  The full original installation keeps
// the same intro/menu tracks at 0/1 and adds road tracks through 13, followed
// by zero directory padding.  Keep the historical name for demo regressions.
inline constexpr std::size_t kDemoMusicSongCount = 10;
inline constexpr std::size_t kFullMusicSongCount = 14;
// The 1992 Cosmonaut 2 beta stores songs 0..7 of the ten-track set in a
// ten-entry directory with two zero slots.
inline constexpr std::size_t kBetaMusicSongCount = 8;
inline constexpr std::size_t kTargetMusicSongCount =
    kDemoMusicSongCount;
inline constexpr std::size_t kMusicChannelCount = 11;
inline constexpr uint8_t kMusicMaximumVolume = 30;

enum class MusicOpcode : uint8_t {
    Delay = 0,
    ChangeProgram = 1,
    NoteOn = 2,
    NoteOff = 3,
    Volume = 4,
    SongEnd = 5,
    LoopBegin = 6,
    Event = 7,
};

struct MusicCommand {
    uint16_t raw = 0;
    MusicOpcode opcode = MusicOpcode::Delay;
    uint8_t channel = 0;
    uint8_t argument = 0;
    std::size_t word_index = 0;

    bool operator==(const MusicCommand& other) const {
        return raw == other.raw &&
            opcode == other.opcode &&
            channel == other.channel &&
            argument == other.argument &&
            word_index == other.word_index;
    }
};

struct MusicInstrument {
    std::array<uint8_t, kMusicInstrumentSlotBytes> bytes{};
};

struct MusicArchiveEntry {
    uint16_t offset = 0;
    uint16_t instrument_count = 0;
    uint16_t decoded_bytes = 0;
    uint16_t end_offset = 0;
    LzsWidths widths{};
    std::size_t consumed_bits = 0;
};

struct DecodedMusicSong {
    std::size_t archive_index = 0;
    std::vector<uint8_t> decoded_bytes;
    std::vector<MusicInstrument> instruments;
    std::vector<MusicCommand> commands;
    LzsDecodeStats decode_stats{};
};

class MusicArchiveError : public std::runtime_error {
public:
    explicit MusicArchiveError(const std::string& message)
        : std::runtime_error(message) {}
};

namespace music_archive_detail {

inline uint16_t read_u16(ByteView bytes, std::size_t offset) {
    if (offset > bytes.size || bytes.size - offset < 2u) {
        throw MusicArchiveError(
            "truncated MUZAX.LZS word at byte " +
            std::to_string(offset));
    }
    return static_cast<uint16_t>(
        static_cast<uint16_t>(bytes.data[offset]) |
        (static_cast<uint16_t>(bytes.data[offset + 1u]) << 8));
}

inline uint8_t read_u8(ByteView bytes, std::size_t offset) {
    if (offset >= bytes.size) {
        throw MusicArchiveError(
            "truncated MUZAX.LZS byte at byte " +
            std::to_string(offset));
    }
    return bytes.data[offset];
}

inline void validate_command(
    const MusicCommand& command,
    std::size_t instrument_count) {
    const std::string location =
        "MUZAX.LZS command " +
        std::to_string(command.word_index);
    // Target dispatch aliases bit 3 through `raw & 7`.  Product records use
    // canonical encodings, so a set alias bit is rejected at the asset seam.
    if ((command.raw & 0x0008u) != 0) {
        throw MusicArchiveError(
            location + " sets the noncanonical opcode alias bit");
    }

    switch (command.opcode) {
    case MusicOpcode::Delay:
        if (command.channel != 0) {
            throw MusicArchiveError(
                location + " gives Delay a channel");
        }
        break;
    case MusicOpcode::ChangeProgram:
        if (command.channel >= kMusicChannelCount) {
            throw MusicArchiveError(
                location + " selects an invalid program channel");
        }
        if (command.argument >= instrument_count) {
            throw MusicArchiveError(
                location + " selects an absent instrument");
        }
        break;
    case MusicOpcode::NoteOn:
    case MusicOpcode::NoteOff:
        if (command.channel >= kMusicChannelCount) {
            throw MusicArchiveError(
                location + " selects an invalid note channel");
        }
        break;
    case MusicOpcode::Volume:
        if (command.channel >= kMusicChannelCount) {
            throw MusicArchiveError(
                location + " selects an invalid volume channel");
        }
        if (command.argument > kMusicMaximumVolume) {
            throw MusicArchiveError(
                location + " selects an invalid volume");
        }
        break;
    case MusicOpcode::SongEnd:
    case MusicOpcode::LoopBegin:
        if (command.channel != 0 || command.argument != 0) {
            throw MusicArchiveError(
                location + " has noncanonical control arguments");
        }
        break;
    case MusicOpcode::Event:
        if (command.channel != 0) {
            throw MusicArchiveError(
                location + " gives Event a channel");
        }
        break;
    }
}

inline DecodedMusicSong decode_song(
    ByteView archive, std::size_t archive_index,
    const MusicArchiveEntry& entry) {
    const std::size_t payload_offset =
        static_cast<std::size_t>(entry.offset) +
        kMusicCodecHeaderBytes;
    const std::size_t payload_bytes =
        static_cast<std::size_t>(entry.end_offset) -
        payload_offset;
    LzsDecodedBlock decoded;
    try {
        decoded = decode_lzs_block(
            ByteView(
                archive.data + payload_offset,
                payload_bytes),
            entry.widths, entry.decoded_bytes);
    } catch (const LzsError& error) {
        throw MusicArchiveError(
            "MUZAX.LZS song " + std::to_string(archive_index) +
            " failed to decode: " + error.what());
    }
    if (!has_canonical_lzs_padding(
            ByteView(
                archive.data + payload_offset,
                payload_bytes),
            decoded.stats.consumed_bits)) {
        throw MusicArchiveError(
            "MUZAX.LZS song " + std::to_string(archive_index) +
            " has noncanonical compressed padding");
    }

    const std::size_t instrument_bytes =
        static_cast<std::size_t>(entry.instrument_count) *
        kMusicInstrumentSlotBytes;
    if (instrument_bytes >= decoded.bytes.size()) {
        throw MusicArchiveError(
            "MUZAX.LZS song " + std::to_string(archive_index) +
            " has no command stream after its instruments");
    }
    if ((decoded.bytes.size() - instrument_bytes) % 2u != 0) {
        throw MusicArchiveError(
            "MUZAX.LZS song " + std::to_string(archive_index) +
            " has an odd command-stream byte count");
    }

    DecodedMusicSong song;
    song.archive_index = archive_index;
    song.decode_stats = decoded.stats;
    song.decoded_bytes = std::move(decoded.bytes);
    song.instruments.reserve(entry.instrument_count);
    for (std::size_t index = 0;
         index < entry.instrument_count; ++index) {
        MusicInstrument instrument;
        const std::size_t offset =
            index * kMusicInstrumentSlotBytes;
        for (std::size_t byte = 0;
             byte < kMusicInstrumentSlotBytes; ++byte) {
            instrument.bytes[byte] =
                song.decoded_bytes[offset + byte];
        }
        song.instruments.push_back(instrument);
    }

    const std::size_t command_bytes =
        song.decoded_bytes.size() - instrument_bytes;
    song.commands.reserve(command_bytes / 2u);
    bool saw_end = false;
    for (std::size_t offset = instrument_bytes;
         offset < song.decoded_bytes.size(); offset += 2u) {
        const uint16_t raw = static_cast<uint16_t>(
            static_cast<uint16_t>(song.decoded_bytes[offset]) |
            (static_cast<uint16_t>(
                 song.decoded_bytes[offset + 1u]) << 8));
        MusicCommand command;
        command.raw = raw;
        command.opcode = static_cast<MusicOpcode>(raw & 7u);
        command.channel =
            static_cast<uint8_t>((raw >> 4) & 0x0Fu);
        command.argument = static_cast<uint8_t>(raw >> 8);
        command.word_index = song.commands.size();
        validate_command(command, song.instruments.size());
        if (command.opcode == MusicOpcode::SongEnd) saw_end = true;
        song.commands.push_back(command);
    }
    if (!saw_end) {
        throw MusicArchiveError(
            "MUZAX.LZS song " + std::to_string(archive_index) +
            " has no SongEnd command");
    }
    return song;
}

} // namespace music_archive_detail

class MusicArchive {
public:
    static MusicArchive parse(std::vector<uint8_t> bytes) {
        const ByteView view(bytes);
        if (view.size == 0) {
            throw MusicArchiveError("MUZAX.LZS is empty");
        }
        if (view.size < kMusicDirectoryEntryBytes) {
            throw MusicArchiveError(
                "MUZAX.LZS directory is truncated");
        }

        const uint16_t first_offset =
            music_archive_detail::read_u16(view, 0);
        if (first_offset == 0 ||
            first_offset % kMusicDirectoryEntryBytes != 0) {
            throw MusicArchiveError(
                "MUZAX.LZS first offset is not a complete directory");
        }
        if (first_offset > view.size) {
            throw MusicArchiveError(
                "MUZAX.LZS directory extends beyond the file");
        }
        const std::size_t count =
            first_offset / kMusicDirectoryEntryBytes;

        std::vector<MusicArchiveEntry> entries;
        entries.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            const std::size_t cursor =
                index * kMusicDirectoryEntryBytes;
            MusicArchiveEntry entry;
            entry.offset =
                music_archive_detail::read_u16(view, cursor);
            entry.instrument_count =
                music_archive_detail::read_u16(view, cursor + 2u);
            entry.decoded_bytes =
                music_archive_detail::read_u16(view, cursor + 4u);
            const bool zero_padding =
                entry.offset == 0 &&
                entry.instrument_count == 0 &&
                entry.decoded_bytes == 0;
            if (zero_padding) {
                // Full MUZAX.LZS reserves a twenty-entry directory but its
                // last six entries are all-zero padding. They are not songs.
                for (std::size_t tail = index + 1u;
                     tail < count; ++tail) {
                    const std::size_t tail_cursor =
                        tail * kMusicDirectoryEntryBytes;
                    if (music_archive_detail::read_u16(
                            view, tail_cursor) != 0 ||
                        music_archive_detail::read_u16(
                            view, tail_cursor + 2u) != 0 ||
                        music_archive_detail::read_u16(
                            view, tail_cursor + 4u) != 0) {
                        throw MusicArchiveError(
                            "MUZAX.LZS has nonzero data after its "
                            "directory padding");
                    }
                }
                break;
            }
            if (entry.offset < first_offset ||
                entry.offset >= view.size) {
                throw MusicArchiveError(
                    "MUZAX.LZS song " + std::to_string(index) +
                    " starts outside the data area");
            }
            if (!entries.empty() &&
                entry.offset <= entries.back().offset) {
                throw MusicArchiveError(
                    "MUZAX.LZS song offsets are not strictly increasing");
            }
            if (entry.instrument_count == 0 ||
                entry.instrument_count > 256u) {
                throw MusicArchiveError(
                    "MUZAX.LZS song " + std::to_string(index) +
                    " has an invalid instrument count");
            }
            if (entry.decoded_bytes == 0) {
                throw MusicArchiveError(
                    "MUZAX.LZS song " + std::to_string(index) +
                    " has zero decoded length");
            }
            entries.push_back(entry);
        }

        if (entries.size() != kDemoMusicSongCount &&
            entries.size() != kFullMusicSongCount &&
            entries.size() != kBetaMusicSongCount) {
            throw MusicArchiveError(
                "MUZAX.LZS has an unsupported song count: " +
                std::to_string(entries.size()));
        }

        for (std::size_t index = 0; index < entries.size(); ++index) {
            const std::size_t end =
                index + 1u < entries.size()
                ? entries[index + 1u].offset
                : view.size;
            if (end > 0xFFFFu ||
                end <= static_cast<std::size_t>(entries[index].offset) +
                    kMusicCodecHeaderBytes) {
                throw MusicArchiveError(
                    "MUZAX.LZS song " + std::to_string(index) +
                    " has no compressed payload");
            }
            entries[index].end_offset =
                static_cast<uint16_t>(end);
            entries[index].widths = {
                music_archive_detail::read_u8(
                    view, entries[index].offset),
                music_archive_detail::read_u8(
                    view, entries[index].offset + 1u),
                music_archive_detail::read_u8(
                    view, entries[index].offset + 2u),
            };
            try {
                lzs_detail::validate_width(
                    "match-length",
                    entries[index].widths.match_length_bits);
                lzs_detail::validate_width(
                    "near-distance",
                    entries[index].widths.near_distance_bits);
                lzs_detail::validate_width(
                    "far-distance",
                    entries[index].widths.far_distance_bits);
            } catch (const LzsError& error) {
                throw MusicArchiveError(
                    "MUZAX.LZS song " + std::to_string(index) +
                    " has invalid codec widths: " + error.what());
            }
        }

        MusicArchive archive(
            std::move(bytes), std::move(entries));
        // Validate every record once at the boundary.  decode() remains a
        // value-returning operation so callers cannot mutate archive state.
        for (std::size_t index = 0;
             index < archive.song_count(); ++index) {
            (void)archive.decode(index);
        }
        return archive;
    }

    static MusicArchive parse(ByteView bytes) {
        if (bytes.size != 0 && bytes.data == nullptr) {
            throw MusicArchiveError(
                "non-empty MUZAX.LZS input has a null pointer");
        }
        std::vector<uint8_t> owned;
        if (bytes.size != 0) {
            owned.assign(bytes.data, bytes.data + bytes.size);
        }
        return parse(std::move(owned));
    }

    std::size_t song_count() const { return entries_.size(); }

    const MusicArchiveEntry& entry(std::size_t index) const {
        if (index >= entries_.size()) {
            throw std::out_of_range(
                "MUZAX.LZS song index is out of range");
        }
        return entries_[index];
    }

    DecodedMusicSong decode(std::size_t index) const {
        return music_archive_detail::decode_song(
            ByteView(bytes_), index, entry(index));
    }

private:
    MusicArchive(
        std::vector<uint8_t> bytes,
        std::vector<MusicArchiveEntry> entries)
        : bytes_(std::move(bytes)),
          entries_(std::move(entries)) {}

    std::vector<uint8_t> bytes_;
    std::vector<MusicArchiveEntry> entries_;
};

} // namespace skyroads
