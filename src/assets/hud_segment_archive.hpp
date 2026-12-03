// Detached reader for SPEED.DAT, OXY_DISP.DAT, and FUL_DISP.DAT.
//
// The caller supplies the table count selected by the target program.  Table
// entries are offsets into the bytes following that table.  Each referenced
// record is a destination offset, width/height pair, and a 0/1/2 mask used to
// recolor one dashboard gauge division.
#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "lzs_decoder.hpp"

namespace skyroads {

struct HudSegment {
    uint16_t destination_offset = 0;
    uint8_t width = 0;
    uint8_t height = 0;
    std::vector<uint8_t> mask;
};

struct HudSegmentArchive {
    std::vector<uint16_t> offsets;
    std::vector<HudSegment> segments;
};

class HudSegmentArchiveError : public std::runtime_error {
public:
    explicit HudSegmentArchiveError(const std::string& message)
        : std::runtime_error(message) {}
};

namespace hud_segment_detail {

inline uint16_t read_u16(ByteView bytes, std::size_t offset) {
    if (offset > bytes.size || bytes.size - offset < 2) {
        throw HudSegmentArchiveError(
            "truncated HUD segment word at byte " +
            std::to_string(offset));
    }
    return static_cast<uint16_t>(
        static_cast<uint16_t>(bytes.data[offset]) |
        (static_cast<uint16_t>(bytes.data[offset + 1]) << 8));
}

inline std::size_t checked_product(
    std::size_t lhs, std::size_t rhs) {
    if (lhs != 0 &&
        rhs > std::numeric_limits<std::size_t>::max() / lhs) {
        throw HudSegmentArchiveError(
            "HUD segment dimensions overflow size_t");
    }
    return lhs * rhs;
}

} // namespace hud_segment_detail

inline HudSegmentArchive decode_hud_segment_archive(
    ByteView bytes, std::size_t segment_count) {
    if (bytes.size != 0 && bytes.data == nullptr) {
        throw HudSegmentArchiveError(
            "non-empty HUD archive has a null data pointer");
    }
    if (segment_count == 0) {
        throw HudSegmentArchiveError(
            "HUD archive segment count is zero");
    }
    if (segment_count >
        std::numeric_limits<std::size_t>::max() / 2u) {
        throw HudSegmentArchiveError(
            "HUD archive table size overflows");
    }
    const std::size_t table_bytes = segment_count * 2u;
    if (table_bytes > bytes.size) {
        throw HudSegmentArchiveError(
            "HUD archive offset table is truncated");
    }
    const std::size_t data_size = bytes.size - table_bytes;

    HudSegmentArchive archive;
    archive.offsets.reserve(segment_count);
    archive.segments.reserve(segment_count);
    for (std::size_t index = 0; index != segment_count; ++index) {
        const uint16_t offset =
            hud_segment_detail::read_u16(bytes, index * 2u);
        if (static_cast<std::size_t>(offset) > data_size ||
            data_size - static_cast<std::size_t>(offset) < 4u) {
            throw HudSegmentArchiveError(
                "HUD segment " + std::to_string(index) +
                " offset is outside the data area");
        }
        if (!archive.offsets.empty() &&
            offset <= archive.offsets.back()) {
            throw HudSegmentArchiveError(
                "HUD segment offsets are not strictly increasing");
        }
        archive.offsets.push_back(offset);
    }
    if (archive.offsets.front() != 0) {
        throw HudSegmentArchiveError(
            "HUD segment data does not begin at offset zero");
    }

    for (std::size_t index = 0; index != segment_count; ++index) {
        const std::size_t start =
            table_bytes + archive.offsets[index];
        const std::size_t end =
            index + 1u < segment_count
            ? table_bytes + archive.offsets[index + 1u]
            : bytes.size;
        if (end < start || end - start < 4u) {
            throw HudSegmentArchiveError(
                "HUD segment " + std::to_string(index) +
                " is truncated");
        }

        HudSegment segment;
        segment.destination_offset =
            hud_segment_detail::read_u16(bytes, start);
        segment.width = bytes.data[start + 2u];
        segment.height = bytes.data[start + 3u];
        if (segment.width == 0 || segment.height == 0) {
            throw HudSegmentArchiveError(
                "HUD segment " + std::to_string(index) +
                " has a zero dimension");
        }
        const std::size_t mask_size =
            hud_segment_detail::checked_product(
                segment.width, segment.height);
        if (end - start != 4u + mask_size) {
            throw HudSegmentArchiveError(
                "HUD segment " + std::to_string(index) +
                " size disagrees with its dimensions");
        }
        segment.mask = std::vector<uint8_t>(
            bytes.data + start + 4u,
            bytes.data + end);
        for (uint8_t value : segment.mask) {
            if (value > 2u) {
                throw HudSegmentArchiveError(
                    "HUD segment " + std::to_string(index) +
                    " has a mask value outside 0/1/2");
            }
        }
        archive.segments.push_back(std::move(segment));
    }
    return archive;
}

inline HudSegmentArchive decode_hud_segment_archive(
    const std::vector<uint8_t>& bytes, std::size_t segment_count) {
    return decode_hud_segment_archive(
        ByteView(bytes), segment_count);
}

} // namespace skyroads
