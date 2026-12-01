// Typed, detached reader for SkyRoads ROADS.LZS.
//
// The archive owns its bytes.  Decoded levels expose gameplay configuration,
// a 72-colour VGA palette, and a row-major road made of seven uint16_t lanes.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "lzs_decoder.hpp"
#include "road_cell.hpp"

namespace skyroads {

inline constexpr std::size_t kRoadsDirectoryEntryBytes = 4;
inline constexpr std::size_t kRoadsPaletteColorCount = 72;
inline constexpr std::size_t kRoadsPaletteBytes =
    kRoadsPaletteColorCount * 3;
inline constexpr std::size_t kRoadsLevelConfigBytes = 6;
inline constexpr std::size_t kRoadsLevelHeaderBytes =
    kRoadsLevelConfigBytes + kRoadsPaletteBytes;
inline constexpr std::size_t kRoadsCodecHeaderBytes = 3;
inline constexpr std::size_t kAttractRoadArchiveIndex = 0;
inline constexpr std::size_t kPlayableLevelCount = 30;

inline std::size_t road_archive_index_for_playable(
    std::size_t level_selector) {
    if (level_selector >= kPlayableLevelCount) {
        throw std::out_of_range(
            "playable level selector is out of range");
    }
    return level_selector + 1;
}

struct LevelConfig {
    uint16_t gravity = 0;
    uint16_t fuel_distance = 0;
    uint16_t oxygen_time = 0;

    bool operator==(const LevelConfig& other) const {
        return gravity == other.gravity &&
            fuel_distance == other.fuel_distance &&
            oxygen_time == other.oxygen_time;
    }
};

struct VgaColor {
    uint8_t red = 0;
    uint8_t green = 0;
    uint8_t blue = 0;
};

using LevelPalette =
    std::array<VgaColor, kRoadsPaletteColorCount>;
using RoadRow = std::array<uint16_t, kRoadLanes>;

struct DecodedRoadLevel {
    std::size_t archive_index = 0;
    LevelConfig config;
    LevelPalette palette;
    std::vector<RoadRow> rows;

    std::size_t decoded_byte_count() const {
        return rows.size() * kRoadRowBytes;
    }

    uint16_t cell(std::size_t row, std::size_t lane) const {
        if (row >= rows.size() || lane >= kRoadLanes) {
            throw std::out_of_range("road cell index is out of range");
        }
        return rows[row][lane];
    }
};

struct RoadsArchiveEntry {
    // Demo and shareware archives keep the 31-entry directory but mark
    // roads they do not ship with offset 0 (docs/audit/editions.md 3.1).
    bool present = true;
    uint16_t offset = 0;
    uint16_t decoded_bytes = 0;
    uint16_t end_offset = 0;
    LzsWidths widths;
};

class RoadsArchiveError : public std::runtime_error {
public:
    explicit RoadsArchiveError(const std::string& message)
        : std::runtime_error(message) {}
};

namespace roads_detail {

inline uint16_t read_u16(ByteView bytes, std::size_t offset) {
    if (offset > bytes.size || bytes.size - offset < 2) {
        throw RoadsArchiveError(
            "truncated ROADS.LZS word at byte " +
            std::to_string(offset));
    }
    return static_cast<uint16_t>(
        static_cast<uint16_t>(bytes.data[offset]) |
        (static_cast<uint16_t>(bytes.data[offset + 1]) << 8));
}

inline uint8_t read_u8(ByteView bytes, std::size_t offset) {
    if (offset >= bytes.size) {
        throw RoadsArchiveError(
            "truncated ROADS.LZS byte at offset " +
            std::to_string(offset));
    }
    return bytes.data[offset];
}

inline std::vector<RoadsArchiveEntry> parse_directory(
    ByteView bytes) {
    if (bytes.size != 0 && bytes.data == nullptr) {
        throw RoadsArchiveError(
            "non-empty ROADS.LZS input has a null data pointer");
    }
    if (bytes.size < kRoadsDirectoryEntryBytes) {
        throw RoadsArchiveError("ROADS.LZS directory is truncated");
    }

    const uint16_t first_offset = read_u16(bytes, 0);
    if (first_offset < kRoadsDirectoryEntryBytes ||
        first_offset % kRoadsDirectoryEntryBytes != 0) {
        throw RoadsArchiveError(
            "ROADS.LZS first offset is not a complete directory");
    }
    if (first_offset > bytes.size) {
        throw RoadsArchiveError(
            "ROADS.LZS directory extends beyond the file");
    }

    const std::size_t count =
        first_offset / kRoadsDirectoryEntryBytes;
    std::vector<RoadsArchiveEntry> entries;
    entries.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        const std::size_t directory_offset =
            index * kRoadsDirectoryEntryBytes;
        const uint16_t offset =
            read_u16(bytes, directory_offset);
        const uint16_t decoded =
            read_u16(bytes, directory_offset + 2);

        if (offset == 0 && index != 0) {
            entries.push_back(RoadsArchiveEntry{false, 0, 0, 0, {}});
            continue;
        }
        if (offset < first_offset || offset >= bytes.size) {
            throw RoadsArchiveError(
                "ROADS.LZS entry " + std::to_string(index) +
                " starts outside the data area");
        }
        const auto previous = std::find_if(
            entries.rbegin(), entries.rend(),
            [](const RoadsArchiveEntry& e) { return e.present; });
        if (previous != entries.rend() &&
            offset <= previous->offset) {
            throw RoadsArchiveError(
                "ROADS.LZS entry offsets are not strictly increasing");
        }
        if (decoded == 0 || decoded % kRoadRowBytes != 0) {
            throw RoadsArchiveError(
                "ROADS.LZS entry " + std::to_string(index) +
                " has a non-row-aligned decoded length");
        }

        entries.push_back(
            RoadsArchiveEntry{true, offset, decoded, 0, {}});
    }

    for (std::size_t index = 0; index < entries.size(); ++index) {
        if (!entries[index].present) continue;
        std::size_t end = bytes.size;
        for (std::size_t next = index + 1; next < entries.size(); ++next) {
            if (entries[next].present) {
                end = entries[next].offset;
                break;
            }
        }
        const std::size_t start = entries[index].offset;
        const std::size_t minimum =
            kRoadsLevelHeaderBytes + kRoadsCodecHeaderBytes;
        if (end < start || end - start <= minimum) {
            throw RoadsArchiveError(
                "ROADS.LZS entry " + std::to_string(index) +
                " has no compressed payload");
        }
        if (end > 0xFFFFu) {
            // Archive offsets are 16-bit; accepting an unaddressable tail
            // would make the final record ambiguous.
            throw RoadsArchiveError(
                "ROADS.LZS data exceeds its 16-bit offset model");
        }
        entries[index].end_offset =
            static_cast<uint16_t>(end);

        const std::size_t codec =
            start + kRoadsLevelHeaderBytes;
        entries[index].widths = LzsWidths{
            read_u8(bytes, codec),
            read_u8(bytes, codec + 1),
            read_u8(bytes, codec + 2),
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
            throw RoadsArchiveError(
                "ROADS.LZS entry " + std::to_string(index) +
                " has invalid codec widths: " + error.what());
        }
    }
    return entries;
}

} // namespace roads_detail

class RoadsArchive {
public:
    static RoadsArchive parse(std::vector<uint8_t> bytes) {
        const ByteView view(bytes);
        std::vector<RoadsArchiveEntry> entries =
            roads_detail::parse_directory(view);
        return RoadsArchive(
            std::move(bytes), std::move(entries));
    }

    static RoadsArchive parse(ByteView bytes) {
        if (bytes.size != 0 && bytes.data == nullptr) {
            throw RoadsArchiveError(
                "non-empty ROADS.LZS input has a null data pointer");
        }
        std::vector<uint8_t> owned;
        if (bytes.size != 0) {
            owned.assign(bytes.data, bytes.data + bytes.size);
        }
        return parse(std::move(owned));
    }

    std::size_t level_count() const { return entries_.size(); }

    const RoadsArchiveEntry& entry(std::size_t index) const {
        if (index >= entries_.size()) {
            throw std::out_of_range(
                "ROADS.LZS entry index is out of range");
        }
        return entries_[index];
    }

    bool present(std::size_t index) const {
        return index < entries_.size() && entries_[index].present;
    }

    std::size_t present_count() const {
        std::size_t n = 0;
        for (const auto& e : entries_) n += e.present ? 1u : 0u;
        return n;
    }

    DecodedRoadLevel decode(std::size_t index) const {
        const RoadsArchiveEntry& metadata = entry(index);
        if (!metadata.present) {
            throw RoadsArchiveError(
                "ROADS.LZS entry " + std::to_string(index) +
                " is not included in this edition");
        }
        const ByteView bytes(bytes_);
        const std::size_t start = metadata.offset;

        DecodedRoadLevel level;
        level.archive_index = index;
        level.config = LevelConfig{
            roads_detail::read_u16(bytes, start),
            roads_detail::read_u16(bytes, start + 2),
            roads_detail::read_u16(bytes, start + 4),
        };

        std::size_t cursor = start + kRoadsLevelConfigBytes;
        for (VgaColor& color : level.palette) {
            color = VgaColor{
                roads_detail::read_u8(bytes, cursor),
                roads_detail::read_u8(bytes, cursor + 1),
                roads_detail::read_u8(bytes, cursor + 2),
            };
            cursor += 3;
            if (color.red > 63 || color.green > 63 ||
                color.blue > 63) {
                throw RoadsArchiveError(
                    "ROADS.LZS entry " + std::to_string(index) +
                    " contains a non-VGA palette component");
            }
        }

        cursor += kRoadsCodecHeaderBytes;
        const ByteView payload(
            bytes.data + cursor,
            static_cast<std::size_t>(metadata.end_offset) - cursor);
        LzsDecodedBlock decoded;
        try {
            decoded = decode_lzs_block(
                payload, metadata.widths, metadata.decoded_bytes);
        } catch (const LzsError& error) {
            throw RoadsArchiveError(
                "ROADS.LZS entry " + std::to_string(index) +
                " failed to decode: " + error.what());
        }
        if (!has_canonical_lzs_padding(
                payload, decoded.stats.consumed_bits)) {
            throw RoadsArchiveError(
                "ROADS.LZS entry " + std::to_string(index) +
                " has trailing or non-zero compressed data");
        }

        level.rows.resize(
            decoded.bytes.size() / kRoadRowBytes);
        std::size_t road_offset = 0;
        for (RoadRow& row : level.rows) {
            for (uint16_t& lane : row) {
                lane = static_cast<uint16_t>(
                    static_cast<uint16_t>(
                        decoded.bytes[road_offset]) |
                    (static_cast<uint16_t>(
                        decoded.bytes[road_offset + 1]) << 8));
                road_offset += 2;
                if ((lane & 0xF800u) != 0 ||
                    (lane & 0x0F00u) > 0x0500u) {
                    throw RoadsArchiveError(
                        "ROADS.LZS entry " +
                        std::to_string(index) +
                        " contains an invalid road word");
                }
            }
        }
        return level;
    }

private:
    RoadsArchive(
        std::vector<uint8_t> bytes,
        std::vector<RoadsArchiveEntry> entries)
        : bytes_(std::move(bytes)),
          entries_(std::move(entries)) {}

    std::vector<uint8_t> bytes_;
    std::vector<RoadsArchiveEntry> entries_;
};

} // namespace skyroads
