// Typed, detached reader for SkyRoads TREKDAT.LZS.
//
// TREKDAT contains exactly eight preprojected phases.  Each packed record
// decodes to a compact index-and-shape stream.  The original loader places
// that stream at (expanded_size - compact_size) in its allocation; initvid's
// expand routine then copies the 624-byte index to offset zero and inserts a
// zero filler after each two-byte VGA scanline span.  This implementation
// models the resulting bytes directly, while retaining both representations
// for byte-level verification.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "lzs_decoder.hpp"

namespace skyroads {

inline constexpr std::size_t kTrekPhaseCount = 8;
inline constexpr std::size_t kTrekVirtualRows = 13;
inline constexpr std::size_t kTrekHalfColumns = 4;
inline constexpr std::size_t kTrekElementCount = 20;
inline constexpr std::size_t kTrekIndexedRoleCount = 6;
inline constexpr std::size_t kTrekIndexEntryCount =
    kTrekVirtualRows * kTrekHalfColumns * kTrekIndexedRoleCount;
inline constexpr std::size_t kTrekIndexBytes =
    kTrekIndexEntryCount * sizeof(uint16_t);
inline constexpr std::size_t kTrekShapeCount =
    kTrekVirtualRows * kTrekHalfColumns * kTrekElementCount;
inline constexpr std::size_t kTrekRecordHeaderBytes = 4;
inline constexpr std::size_t kTrekCodecHeaderBytes = 3;
inline constexpr std::size_t kTrekScreenWidth = 320;
inline constexpr std::size_t kTrekScreenHeight = 200;
inline constexpr uint8_t kTrekSpanTerminator = 0xFF;
inline constexpr LzsWidths kTrekCodecWidths{4, 10, 13};

// table_t's six fields, in the exact order stored in each 12-byte index row.
enum class TrekShapeRole : uint8_t {
    Slab = 0,
    Inside = 1,
    Outside = 2,
    Front = 3,
    Tunnel = 4,
    DoubleWall = 5,
};

// The twenty streams generated for each (virtual row, half-column).  These
// names are semantic evidence; the ordinal values are what the target asset
// and index table prove.
enum class TrekElement : uint8_t {
    PlateRoof = 0,
    PlateSide = 1,
    PlateFront = 2,
    Inside = 3,
    WallRoof = 4,
    WallSide = 5,
    WallFront = 6,
    ArchFrontLeft = 7,
    ArchFrontRight = 8,
    TunnelRoof1 = 9,
    TunnelRoof2 = 10,
    TunnelRoof3 = 11,
    TunnelRoof4 = 12,
    TunnelRoof5 = 13,
    TunnelRoof6 = 14,
    TunnelFrontLeft = 15,
    TunnelFrontRight = 16,
    DoubleWallRoof = 17,
    DoubleWallSide = 18,
    DoubleWallFront = 19,
};

inline constexpr std::array<TrekElement, kTrekIndexedRoleCount>
    kTrekIndexedElements{{
        TrekElement::PlateRoof,
        TrekElement::Inside,
        TrekElement::WallRoof,
        TrekElement::WallFront,
        TrekElement::TunnelRoof1,
        TrekElement::DoubleWallRoof,
    }};

struct TrekSpan {
    // Distance from the x=160 centre line to the outer edge.  The original
    // left draw subtracts it; the right draw mirrors it.
    uint8_t outer_offset = 0;
    uint8_t length = 0;
};

struct TrekShape {
    uint8_t palette_index = 0;
    uint16_t first_scanline_center = 0;
    uint16_t expanded_offset = 0;
    uint16_t compact_offset = 0;
    TrekElement element = TrekElement::PlateRoof;
    std::vector<TrekSpan> spans;
};

struct TrekPhaseRecord {
    uint16_t expanded_bytes = 0;
    uint16_t compact_bytes = 0;
    uint16_t staging_offset = 0;
    LzsWidths widths;
    std::size_t file_offset = 0;
    std::size_t payload_offset = 0;
    std::size_t payload_bytes = 0;
    std::size_t consumed_bits = 0;
};

class TrekArchiveError : public std::runtime_error {
public:
    explicit TrekArchiveError(const std::string& message)
        : std::runtime_error(message) {}
};

namespace trek_detail {

inline uint16_t read_u16(ByteView bytes, std::size_t offset,
                         const char* context) {
    if (offset > bytes.size || bytes.size - offset < 2) {
        throw TrekArchiveError(
            std::string("truncated ") + context + " word at byte " +
            std::to_string(offset));
    }
    return static_cast<uint16_t>(
        static_cast<uint16_t>(bytes.data[offset]) |
        (static_cast<uint16_t>(bytes.data[offset + 1]) << 8));
}

inline uint8_t read_u8(ByteView bytes, std::size_t offset,
                       const char* context) {
    if (offset >= bytes.size) {
        throw TrekArchiveError(
            std::string("truncated ") + context + " byte at byte " +
            std::to_string(offset));
    }
    return bytes.data[offset];
}

inline std::size_t checked_shape_ordinal(
    std::size_t row, std::size_t half_column, std::size_t element) {
    if (row >= kTrekVirtualRows) {
        throw std::out_of_range("TREK virtual row is out of range");
    }
    if (half_column >= kTrekHalfColumns) {
        throw std::out_of_range("TREK half-column is out of range");
    }
    if (element >= kTrekElementCount) {
        throw std::out_of_range("TREK element is out of range");
    }
    return (row * kTrekHalfColumns + half_column) *
        kTrekElementCount + element;
}

inline std::size_t checked_index_ordinal(
    std::size_t row, std::size_t half_column, std::size_t role) {
    if (row >= kTrekVirtualRows) {
        throw std::out_of_range("TREK virtual row is out of range");
    }
    if (half_column >= kTrekHalfColumns) {
        throw std::out_of_range("TREK half-column is out of range");
    }
    if (role >= kTrekIndexedRoleCount) {
        throw std::out_of_range("TREK indexed role is out of range");
    }
    return (row * kTrekHalfColumns + half_column) *
        kTrekIndexedRoleCount + role;
}

inline void append_u16(
    std::vector<uint8_t>& bytes, uint16_t value) {
    bytes.push_back(static_cast<uint8_t>(value));
    bytes.push_back(static_cast<uint8_t>(value >> 8));
}

} // namespace trek_detail

class TrekPhase {
public:
    const TrekPhaseRecord& record() const { return record_; }
    const std::vector<uint8_t>& compact_bytes() const {
        return compact_bytes_;
    }
    const std::vector<uint8_t>& expanded_bytes() const {
        return expanded_bytes_;
    }
    const std::vector<TrekShape>& shapes() const { return shapes_; }
    const std::array<uint16_t, kTrekIndexEntryCount>&
    index_offsets() const {
        return index_offsets_;
    }

    const TrekShape& shape(
        std::size_t row, std::size_t half_column,
        TrekElement element) const {
        return shapes_[trek_detail::checked_shape_ordinal(
            row, half_column, static_cast<std::size_t>(element))];
    }

    uint16_t index_offset(
        std::size_t row, std::size_t half_column,
        TrekShapeRole role) const {
        return index_offsets_[trek_detail::checked_index_ordinal(
            row, half_column, static_cast<std::size_t>(role))];
    }

    const TrekShape& indexed_shape(
        std::size_t row, std::size_t half_column,
        TrekShapeRole role) const {
        return shapes_[index_shape_ordinals_[
            trek_detail::checked_index_ordinal(
                row, half_column, static_cast<std::size_t>(role))]];
    }

private:
    friend TrekPhase decode_trek_phase(
        std::vector<uint8_t>, const TrekPhaseRecord&);

    TrekPhaseRecord record_;
    std::vector<uint8_t> compact_bytes_;
    std::vector<uint8_t> expanded_bytes_;
    std::vector<TrekShape> shapes_;
    std::array<uint16_t, kTrekIndexEntryCount> index_offsets_{};
    std::array<uint16_t, kTrekIndexEntryCount>
        index_shape_ordinals_{};
};

inline TrekPhase decode_trek_phase(
    std::vector<uint8_t> compact,
    const TrekPhaseRecord& metadata) {
    if (compact.size() != metadata.compact_bytes) {
        throw TrekArchiveError(
            "TREK compact stream length does not match its record");
    }
    if (metadata.expanded_bytes <= metadata.compact_bytes) {
        throw TrekArchiveError(
            "TREK expanded length must exceed compact length");
    }
    const std::size_t staging =
        static_cast<std::size_t>(metadata.expanded_bytes) -
        metadata.compact_bytes;
    if (staging != metadata.staging_offset) {
        throw TrekArchiveError(
            "TREK staging offset does not match its two lengths");
    }
    if (compact.size() < kTrekIndexBytes) {
        throw TrekArchiveError("TREK compact index is truncated");
    }

    TrekPhase phase;
    phase.record_ = metadata;
    phase.compact_bytes_ = std::move(compact);
    const ByteView source(phase.compact_bytes_);

    phase.expanded_bytes_.reserve(metadata.expanded_bytes);
    phase.expanded_bytes_.insert(
        phase.expanded_bytes_.end(), source.data,
        source.data + kTrekIndexBytes);
    for (std::size_t index = 0;
         index < kTrekIndexEntryCount; ++index) {
        phase.index_offsets_[index] =
            trek_detail::read_u16(
                source, index * 2, "TREK index");
    }

    std::size_t cursor = kTrekIndexBytes;
    phase.shapes_.reserve(kTrekShapeCount);
    for (std::size_t ordinal = 0;
         ordinal < kTrekShapeCount; ++ordinal) {
        if (cursor > source.size || source.size - cursor < 4) {
            throw TrekArchiveError(
                "TREK compact shape " + std::to_string(ordinal) +
                " is truncated");
        }
        if (cursor > std::numeric_limits<uint16_t>::max() ||
            phase.expanded_bytes_.size() >
                std::numeric_limits<uint16_t>::max()) {
            throw TrekArchiveError(
                "TREK shape offset exceeds the 16-bit target model");
        }

        TrekShape shape;
        shape.compact_offset = static_cast<uint16_t>(cursor);
        shape.expanded_offset = static_cast<uint16_t>(
            phase.expanded_bytes_.size());
        shape.element = static_cast<TrekElement>(
            ordinal % kTrekElementCount);
        shape.palette_index =
            trek_detail::read_u8(source, cursor, "TREK shape");
        shape.first_scanline_center =
            trek_detail::read_u16(
                source, cursor + 1, "TREK shape");
        cursor += 3;

        phase.expanded_bytes_.push_back(shape.palette_index);
        trek_detail::append_u16(
            phase.expanded_bytes_, shape.first_scanline_center);

        for (;;) {
            const uint8_t outer =
                trek_detail::read_u8(
                    source, cursor, "TREK shape span");
            ++cursor;
            phase.expanded_bytes_.push_back(outer);
            if (outer == kTrekSpanTerminator) break;

            const uint8_t length =
                trek_detail::read_u8(
                    source, cursor, "TREK shape span");
            ++cursor;
            shape.spans.push_back(TrekSpan{outer, length});
            phase.expanded_bytes_.push_back(length);
            // initvid.expand inserts this byte for the EGA representation.
            phase.expanded_bytes_.push_back(0);
        }

        if (shape.palette_index > 73) {
            throw TrekArchiveError(
                "TREK shape " + std::to_string(ordinal) +
                " uses an out-of-range palette index");
        }
        if (shape.first_scanline_center >=
                kTrekScreenWidth * kTrekScreenHeight ||
            shape.first_scanline_center %
                    kTrekScreenWidth !=
                kTrekScreenWidth / 2) {
            throw TrekArchiveError(
                "TREK shape " + std::to_string(ordinal) +
                " does not begin on the target x=160 centre line");
        }
        for (std::size_t line = 0;
             line < shape.spans.size(); ++line) {
            const std::size_t center =
                static_cast<std::size_t>(
                    shape.first_scanline_center) +
                line * kTrekScreenWidth;
            const TrekSpan span = shape.spans[line];
            const std::size_t row_begin =
                center / kTrekScreenWidth * kTrekScreenWidth;
            const std::size_t row_end =
                row_begin + kTrekScreenWidth;
            const bool left_valid =
                span.outer_offset <= center - row_begin &&
                center - span.outer_offset + span.length <= row_end;
            const bool right_valid =
                center != row_begin &&
                center - 1u + span.outer_offset < row_end &&
                span.length <=
                    center - row_begin + span.outer_offset;
            if (center >=
                    kTrekScreenWidth * kTrekScreenHeight ||
                !left_valid || !right_valid) {
                throw TrekArchiveError(
                    "TREK shape " + std::to_string(ordinal) +
                    " has a span outside the 320x200 target buffer");
            }
        }
        phase.shapes_.push_back(std::move(shape));
    }

    if (cursor != source.size) {
        throw TrekArchiveError(
            "TREK compact phase has trailing shape data");
    }
    if (phase.expanded_bytes_.size() != metadata.expanded_bytes) {
        throw TrekArchiveError(
            "TREK initvid expansion length does not match its record");
    }

    for (std::size_t row = 0; row < kTrekVirtualRows; ++row) {
        for (std::size_t column = 0;
             column < kTrekHalfColumns; ++column) {
            for (std::size_t role = 0;
                 role < kTrekIndexedRoleCount; ++role) {
                const std::size_t index =
                    trek_detail::checked_index_ordinal(
                        row, column, role);
                const std::size_t element =
                    static_cast<std::size_t>(
                        kTrekIndexedElements[role]);
                const std::size_t shape_ordinal =
                    trek_detail::checked_shape_ordinal(
                        row, column, element);
                const uint16_t expected =
                    phase.shapes_[shape_ordinal].expanded_offset;
                if (phase.index_offsets_[index] != expected) {
                    throw TrekArchiveError(
                        "TREK index " + std::to_string(index) +
                        " does not address its typed shape");
                }
                phase.index_shape_ordinals_[index] =
                    static_cast<uint16_t>(shape_ordinal);
            }
        }
    }
    return phase;
}

class TrekArchive {
public:
    static TrekArchive parse(std::vector<uint8_t> bytes) {
        if (bytes.empty()) {
            throw TrekArchiveError("TREKDAT.LZS is empty");
        }
        const ByteView input(bytes);
        std::array<TrekPhase, kTrekPhaseCount> phases;
        std::size_t cursor = 0;

        for (std::size_t index = 0;
             index < kTrekPhaseCount; ++index) {
            if (cursor > input.size ||
                input.size - cursor <
                    kTrekRecordHeaderBytes +
                        kTrekCodecHeaderBytes) {
                throw TrekArchiveError(
                    "TREK phase " + std::to_string(index) +
                    " header is truncated");
            }

            TrekPhaseRecord record;
            record.file_offset = cursor;
            record.expanded_bytes =
                trek_detail::read_u16(
                    input, cursor, "TREK expanded length");
            record.compact_bytes =
                trek_detail::read_u16(
                    input, cursor + 2, "TREK compact length");
            if (record.expanded_bytes <= record.compact_bytes) {
                throw TrekArchiveError(
                    "TREK phase " + std::to_string(index) +
                    " has invalid expanded/compact lengths");
            }
            record.staging_offset = static_cast<uint16_t>(
                record.expanded_bytes - record.compact_bytes);
            record.widths = LzsWidths{
                trek_detail::read_u8(
                    input, cursor + 4, "TREK codec"),
                trek_detail::read_u8(
                    input, cursor + 5, "TREK codec"),
                trek_detail::read_u8(
                    input, cursor + 6, "TREK codec"),
            };
            if (record.widths.match_length_bits !=
                    kTrekCodecWidths.match_length_bits ||
                record.widths.near_distance_bits !=
                    kTrekCodecWidths.near_distance_bits ||
                record.widths.far_distance_bits !=
                    kTrekCodecWidths.far_distance_bits) {
                throw TrekArchiveError(
                    "TREK phase " + std::to_string(index) +
                    " does not use the target 4/10/13 codec");
            }

            record.payload_offset =
                cursor + kTrekRecordHeaderBytes +
                    kTrekCodecHeaderBytes;
            const ByteView tail(
                input.data + record.payload_offset,
                input.size - record.payload_offset);
            LzsDecodedBlock decoded;
            try {
                decoded = decode_lzs_block(
                    tail, record.widths, record.compact_bytes);
            } catch (const LzsError& error) {
                throw TrekArchiveError(
                    "TREK phase " + std::to_string(index) +
                    " failed to decode: " + error.what());
            }
            record.consumed_bits = decoded.stats.consumed_bits;
            record.payload_bytes =
                (record.consumed_bits + 7u) / 8u;
            if (record.payload_bytes > tail.size) {
                throw TrekArchiveError(
                    "TREK phase compressed length exceeds the file");
            }
            const ByteView payload(
                tail.data, record.payload_bytes);
            if (!has_canonical_lzs_padding(
                    payload, record.consumed_bits)) {
                throw TrekArchiveError(
                    "TREK phase " + std::to_string(index) +
                    " has non-zero compressed padding");
            }
            cursor = record.payload_offset + record.payload_bytes;
            phases[index] = decode_trek_phase(
                std::move(decoded.bytes), record);
        }

        if (cursor != input.size) {
            throw TrekArchiveError(
                "TREKDAT.LZS has data after its eight phases");
        }
        return TrekArchive(std::move(bytes), std::move(phases));
    }

    static TrekArchive parse(ByteView bytes) {
        if (bytes.size != 0 && bytes.data == nullptr) {
            throw TrekArchiveError(
                "non-empty TREKDAT.LZS input has a null data pointer");
        }
        std::vector<uint8_t> owned;
        if (bytes.size != 0) {
            owned.assign(bytes.data, bytes.data + bytes.size);
        }
        return parse(std::move(owned));
    }

    const TrekPhase& phase(std::size_t index) const {
        if (index >= phases_.size()) {
            throw std::out_of_range("TREK phase is out of range");
        }
        return phases_[index];
    }

    const std::array<TrekPhase, kTrekPhaseCount>& phases() const {
        return phases_;
    }

    // The lowest scanline any shape reaches, relative to the projection's
    // first line: 105 in every release, 125 in the 1992 Cosmonaut 2 beta,
    // whose camera projects the road taller.
    std::size_t lowest_span_row() const { return lowest_span_row_; }

private:
    TrekArchive(
        std::vector<uint8_t> bytes,
        std::array<TrekPhase, kTrekPhaseCount> phases)
        : bytes_(std::move(bytes)), phases_(std::move(phases)) {
        for (const TrekPhase& phase : phases_) {
            for (std::size_t row = 0; row < kTrekVirtualRows; ++row) {
                for (std::size_t half = 0; half < kTrekHalfColumns; ++half) {
                    for (std::size_t e = 0; e < kTrekElementCount; ++e) {
                        const TrekShape& shape =
                            phase.shape(row, half, static_cast<TrekElement>(e));
                        if (shape.spans.empty()) continue;
                        const std::size_t last =
                            shape.first_scanline_center / kTrekScreenWidth +
                            shape.spans.size() - 1u;
                        lowest_span_row_ = std::max(lowest_span_row_, last);
                    }
                }
            }
        }
    }

    std::vector<uint8_t> bytes_;
    std::array<TrekPhase, kTrekPhaseCount> phases_;
    std::size_t lowest_span_row_ = 0;
};

} // namespace skyroads
