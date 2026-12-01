// Detached reader for SkyRoads CMAP/PICT .LZS resources.
//
// These files are record streams.  CMAP carries 6-bit VGA RGB values plus
// the original EGA lookup words.  Each PICT record carries a destination
// address, dimensions, three LZS bit widths, and one byte-aligned compressed
// indexed image.  Product code receives owned, typed data; DOS pointers,
// segments, file handles, and pack-library state are not exposed.
#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "lzs_decoder.hpp"

namespace skyroads {

struct PicturePaletteColor {
    uint8_t red = 0;
    uint8_t green = 0;
    uint8_t blue = 0;

    bool operator==(const PicturePaletteColor& other) const {
        return red == other.red &&
            green == other.green &&
            blue == other.blue;
    }
};

struct IndexedPicture {
    uint16_t destination_offset = 0;
    uint16_t lines = 0;
    uint16_t line_length = 0;
    LzsWidths widths{};
    LzsDecodeStats decode_stats{};
    std::size_t packed_offset = 0;
    std::size_t packed_bytes = 0;
    std::vector<uint8_t> pixels;

    std::size_t decoded_size() const { return pixels.size(); }
};

struct PictureArchive {
    std::vector<PicturePaletteColor> palette;
    std::vector<uint16_t> ega_colors;
    std::vector<IndexedPicture> pictures;
};

class PictureArchiveError : public std::runtime_error {
public:
    explicit PictureArchiveError(const std::string& message)
        : std::runtime_error(message) {}
};

namespace picture_archive_detail {

inline uint16_t read_u16(ByteView bytes, std::size_t offset) {
    if (offset > bytes.size || bytes.size - offset < 2) {
        throw PictureArchiveError(
            "truncated picture-resource word at byte " +
            std::to_string(offset));
    }
    return static_cast<uint16_t>(
        static_cast<uint16_t>(bytes.data[offset]) |
        (static_cast<uint16_t>(bytes.data[offset + 1]) << 8));
}

inline uint8_t read_u8(ByteView bytes, std::size_t offset) {
    if (offset >= bytes.size) {
        throw PictureArchiveError(
            "truncated picture-resource byte at byte " +
            std::to_string(offset));
    }
    return bytes.data[offset];
}

inline bool tag_is(
    ByteView bytes, std::size_t offset,
    char a, char b, char c, char d) {
    return offset <= bytes.size && bytes.size - offset >= 4 &&
        bytes.data[offset] == static_cast<uint8_t>(a) &&
        bytes.data[offset + 1] == static_cast<uint8_t>(b) &&
        bytes.data[offset + 2] == static_cast<uint8_t>(c) &&
        bytes.data[offset + 3] == static_cast<uint8_t>(d);
}

inline std::string printable_tag(ByteView bytes, std::size_t offset) {
    std::string value;
    for (std::size_t index = 0;
         index != 4 && offset + index < bytes.size; ++index) {
        const uint8_t byte = bytes.data[offset + index];
        value.push_back(
            byte >= 0x20u && byte <= 0x7Eu
                ? static_cast<char>(byte)
                : '?');
    }
    return value;
}

inline std::size_t checked_product(
    std::size_t lhs, std::size_t rhs, const char* field) {
    if (lhs != 0 &&
        rhs > std::numeric_limits<std::size_t>::max() / lhs) {
        throw PictureArchiveError(
            std::string("picture-resource ") + field +
            " overflows size_t");
    }
    return lhs * rhs;
}

inline std::size_t packed_bytes_for_bits(std::size_t bits) {
    if (bits > std::numeric_limits<std::size_t>::max() - 7u) {
        throw PictureArchiveError(
            "picture-resource compressed bit count overflows");
    }
    return (bits + 7u) / 8u;
}

inline bool zero_tail_padding(
    ByteView payload, std::size_t consumed_bits) {
    const std::size_t packed_bytes =
        packed_bytes_for_bits(consumed_bits);
    if (packed_bytes > payload.size) return false;
    const unsigned used =
        static_cast<unsigned>(consumed_bits % 8u);
    if (used == 0) return true;
    if (packed_bytes == 0 || payload.data == nullptr) return false;
    const unsigned unused = 8u - used;
    const uint8_t mask = static_cast<uint8_t>(
        (uint16_t{1} << unused) - 1u);
    return (payload.data[packed_bytes - 1] & mask) == 0;
}

} // namespace picture_archive_detail

inline PictureArchive decode_picture_archive(ByteView bytes) {
    if (bytes.size != 0 && bytes.data == nullptr) {
        throw PictureArchiveError(
            "non-empty picture resource has a null data pointer");
    }
    if (bytes.size == 0) {
        throw PictureArchiveError("picture resource is empty");
    }

    PictureArchive archive;
    bool saw_palette = false;
    std::size_t cursor = 0;
    while (cursor < bytes.size) {
        if (picture_archive_detail::tag_is(
                bytes, cursor, 'C', 'M', 'A', 'P')) {
            if (saw_palette) {
                throw PictureArchiveError(
                    "picture resource contains multiple CMAP records");
            }
            const uint8_t color_count =
                picture_archive_detail::read_u8(bytes, cursor + 4u);
            if (color_count == 0) {
                throw PictureArchiveError(
                    "picture resource CMAP has zero colors");
            }
            const std::size_t palette_bytes =
                picture_archive_detail::checked_product(
                    color_count, 3u, "palette size");
            const std::size_t ega_bytes =
                picture_archive_detail::checked_product(
                    color_count, 2u, "EGA table size");
            const std::size_t record_bytes =
                5u + palette_bytes + ega_bytes;
            if (cursor > bytes.size ||
                record_bytes > bytes.size - cursor) {
                throw PictureArchiveError(
                    "picture resource CMAP is truncated");
            }

            archive.palette.reserve(color_count);
            std::size_t color_cursor = cursor + 5u;
            for (std::size_t index = 0;
                 index != color_count; ++index) {
                const PicturePaletteColor color{
                    bytes.data[color_cursor],
                    bytes.data[color_cursor + 1u],
                    bytes.data[color_cursor + 2u],
                };
                if (color.red > 63u ||
                    color.green > 63u ||
                    color.blue > 63u) {
                    throw PictureArchiveError(
                        "picture resource CMAP contains a "
                        "non-VGA component");
                }
                archive.palette.push_back(color);
                color_cursor += 3u;
            }
            archive.ega_colors.reserve(color_count);
            for (std::size_t index = 0;
                 index != color_count; ++index) {
                archive.ega_colors.push_back(
                    picture_archive_detail::read_u16(
                        bytes, color_cursor));
                color_cursor += 2u;
            }
            saw_palette = true;
            cursor += record_bytes;
            continue;
        }

        if (picture_archive_detail::tag_is(
                bytes, cursor, 'P', 'I', 'C', 'T')) {
            if (!saw_palette) {
                throw PictureArchiveError(
                    "picture resource PICT precedes CMAP");
            }
            constexpr std::size_t kHeaderBytes = 4u + 6u + 3u;
            if (cursor > bytes.size ||
                kHeaderBytes > bytes.size - cursor) {
                throw PictureArchiveError(
                    "picture resource PICT header is truncated");
            }

            IndexedPicture picture;
            picture.destination_offset =
                picture_archive_detail::read_u16(bytes, cursor + 4u);
            picture.lines =
                picture_archive_detail::read_u16(bytes, cursor + 6u);
            picture.line_length =
                picture_archive_detail::read_u16(bytes, cursor + 8u);
            if (picture.lines == 0 || picture.line_length == 0) {
                throw PictureArchiveError(
                    "picture resource PICT has a zero dimension");
            }
            picture.widths = {
                picture_archive_detail::read_u8(bytes, cursor + 10u),
                picture_archive_detail::read_u8(bytes, cursor + 11u),
                picture_archive_detail::read_u8(bytes, cursor + 12u),
            };
            const std::size_t output_size =
                picture_archive_detail::checked_product(
                    picture.lines, picture.line_length,
                    "decoded image size");
            const std::size_t payload_offset =
                cursor + kHeaderBytes;
            const ByteView payload(
                bytes.data + payload_offset,
                bytes.size - payload_offset);

            LzsDecodedBlock decoded;
            try {
                decoded = decode_lzs_block(
                    payload, picture.widths, output_size);
            } catch (const LzsError& error) {
                throw PictureArchiveError(
                    "picture resource PICT failed to decode: " +
                    std::string(error.what()));
            }
            picture.packed_offset = payload_offset;
            picture.packed_bytes =
                picture_archive_detail::packed_bytes_for_bits(
                    decoded.stats.consumed_bits);
            if (picture.packed_bytes == 0 ||
                picture.packed_bytes > payload.size ||
                !picture_archive_detail::zero_tail_padding(
                    payload, decoded.stats.consumed_bits)) {
                throw PictureArchiveError(
                    "picture resource PICT has invalid byte padding");
            }
            picture.decode_stats = decoded.stats;
            picture.pixels = std::move(decoded.bytes);
            cursor = payload_offset + picture.packed_bytes;
            archive.pictures.push_back(std::move(picture));
            continue;
        }

        throw PictureArchiveError(
            "unsupported picture-resource tag '" +
            picture_archive_detail::printable_tag(bytes, cursor) +
            "' at byte " + std::to_string(cursor));
    }

    if (!saw_palette) {
        throw PictureArchiveError(
            "picture resource contains no CMAP record");
    }
    if (archive.pictures.empty()) {
        throw PictureArchiveError(
            "picture resource contains no PICT record");
    }
    return archive;
}

inline PictureArchive decode_picture_archive(
    const std::vector<uint8_t>& bytes) {
    return decode_picture_archive(ByteView(bytes));
}

// Some product-facing menu resources concatenate several ordinary
// CMAP/PICT streams.  Gameplay resources intentionally continue to use the
// stricter single-archive decoder above.  This helper walks record
// boundaries using the same LZS decoder, then delegates every slice back to
// the strict decoder so palette and padding validation stay identical.
inline std::vector<PictureArchive> decode_picture_archive_sequence(
    ByteView bytes) {
    if (bytes.size != 0 && bytes.data == nullptr) {
        throw PictureArchiveError(
            "non-empty picture sequence has a null data pointer");
    }
    if (bytes.size == 0) {
        throw PictureArchiveError("picture sequence is empty");
    }

    std::vector<PictureArchive> result;
    std::size_t segment_start = 0;
    std::size_t cursor = 0;
    bool saw_palette = false;
    bool saw_picture = false;
    while (cursor < bytes.size) {
        if (picture_archive_detail::tag_is(
                bytes, cursor, 'C', 'M', 'A', 'P')) {
            if (saw_palette) {
                if (!saw_picture) {
                    // Palette-only records occur in the intro stream as
                    // timed fades.  A static product frame has no pixels to
                    // associate with them, so retain the newest palette for
                    // the following PICT group.
                    segment_start = cursor;
                } else {
                    result.push_back(decode_picture_archive(
                        ByteView(
                            bytes.data + segment_start,
                            cursor - segment_start)));
                    segment_start = cursor;
                    saw_picture = false;
                }
            }
            const uint8_t colors =
                picture_archive_detail::read_u8(bytes, cursor + 4u);
            if (colors == 0) {
                throw PictureArchiveError(
                    "picture sequence CMAP has zero colors");
            }
            const std::size_t record_bytes =
                5u +
                picture_archive_detail::checked_product(
                    colors, 3u, "sequence palette size") +
                picture_archive_detail::checked_product(
                    colors, 2u, "sequence EGA table size");
            if (record_bytes > bytes.size - cursor) {
                throw PictureArchiveError(
                    "picture sequence CMAP is truncated");
            }
            saw_palette = true;
            cursor += record_bytes;
            continue;
        }

        if (picture_archive_detail::tag_is(
                bytes, cursor, 'P', 'I', 'C', 'T')) {
            if (!saw_palette) {
                throw PictureArchiveError(
                    "picture sequence PICT precedes CMAP");
            }
            constexpr std::size_t kHeaderBytes = 13u;
            if (kHeaderBytes > bytes.size - cursor) {
                throw PictureArchiveError(
                    "picture sequence PICT header is truncated");
            }
            const uint16_t lines =
                picture_archive_detail::read_u16(bytes, cursor + 6u);
            const uint16_t width =
                picture_archive_detail::read_u16(bytes, cursor + 8u);
            if (lines == 0 || width == 0) {
                throw PictureArchiveError(
                    "picture sequence PICT has a zero dimension");
            }
            const LzsWidths widths{
                picture_archive_detail::read_u8(bytes, cursor + 10u),
                picture_archive_detail::read_u8(bytes, cursor + 11u),
                picture_archive_detail::read_u8(bytes, cursor + 12u),
            };
            const std::size_t decoded_size =
                picture_archive_detail::checked_product(
                    lines, width, "sequence decoded image size");
            const std::size_t payload_offset =
                cursor + kHeaderBytes;
            const ByteView payload(
                bytes.data + payload_offset,
                bytes.size - payload_offset);
            LzsDecodedBlock decoded;
            try {
                decoded = decode_lzs_block(
                    payload, widths, decoded_size);
            } catch (const LzsError& error) {
                throw PictureArchiveError(
                    "picture sequence PICT failed to decode: " +
                    std::string(error.what()));
            }
            const std::size_t packed =
                picture_archive_detail::packed_bytes_for_bits(
                    decoded.stats.consumed_bits);
            if (packed == 0 || packed > payload.size ||
                !picture_archive_detail::zero_tail_padding(
                    payload, decoded.stats.consumed_bits)) {
                throw PictureArchiveError(
                    "picture sequence PICT has invalid byte padding");
            }
            cursor = payload_offset + packed;
            saw_picture = true;
            continue;
        }

        throw PictureArchiveError(
            "unsupported picture-sequence tag '" +
            picture_archive_detail::printable_tag(bytes, cursor) +
            "' at byte " + std::to_string(cursor));
    }
    if (!saw_palette || !saw_picture) {
        throw PictureArchiveError(
            "picture sequence has no complete CMAP/PICT stream");
    }
    result.push_back(decode_picture_archive(
        ByteView(
            bytes.data + segment_start,
            bytes.size - segment_start)));
    return result;
}

inline std::vector<PictureArchive> decode_picture_archive_sequence(
    const std::vector<uint8_t>& bytes) {
    return decode_picture_archive_sequence(ByteView(bytes));
}

// Preserve every CMAP in a concatenated product stream, including palette-
// only records that form timed fades before the following PICT.  The static
// archive decoder above intentionally collapses those records; flow code
// needs this complete sequence to reproduce the original transitions.
inline std::vector<std::vector<PicturePaletteColor>>
decode_picture_palette_sequence(ByteView bytes) {
    if (bytes.size != 0 && bytes.data == nullptr) {
        throw PictureArchiveError(
            "non-empty palette sequence has a null data pointer");
    }
    if (bytes.size == 0) {
        throw PictureArchiveError("palette sequence is empty");
    }
    std::vector<std::vector<PicturePaletteColor>> result;
    std::size_t cursor = 0;
    while (cursor < bytes.size) {
        if (picture_archive_detail::tag_is(
                bytes, cursor, 'C', 'M', 'A', 'P')) {
            const uint8_t colors =
                picture_archive_detail::read_u8(
                    bytes, cursor + 4u);
            if (colors == 0) {
                throw PictureArchiveError(
                    "palette sequence CMAP has zero colors");
            }
            const std::size_t palette_bytes =
                picture_archive_detail::checked_product(
                    colors, 3u, "palette-sequence palette size");
            const std::size_t ega_bytes =
                picture_archive_detail::checked_product(
                    colors, 2u, "palette-sequence EGA size");
            const std::size_t record_bytes =
                5u + palette_bytes + ega_bytes;
            if (record_bytes > bytes.size - cursor) {
                throw PictureArchiveError(
                    "palette sequence CMAP is truncated");
            }
            std::vector<PicturePaletteColor> palette;
            palette.reserve(colors);
            std::size_t component = cursor + 5u;
            for (std::size_t index = 0; index < colors; ++index) {
                const PicturePaletteColor color{
                    bytes.data[component],
                    bytes.data[component + 1u],
                    bytes.data[component + 2u],
                };
                if (color.red > 63u ||
                    color.green > 63u ||
                    color.blue > 63u) {
                    throw PictureArchiveError(
                        "palette sequence contains a non-VGA component");
                }
                palette.push_back(color);
                component += 3u;
            }
            result.push_back(std::move(palette));
            cursor += record_bytes;
            continue;
        }
        if (picture_archive_detail::tag_is(
                bytes, cursor, 'P', 'I', 'C', 'T')) {
            constexpr std::size_t kHeaderBytes = 13u;
            if (kHeaderBytes > bytes.size - cursor) {
                throw PictureArchiveError(
                    "palette sequence PICT header is truncated");
            }
            const uint16_t lines =
                picture_archive_detail::read_u16(
                    bytes, cursor + 6u);
            const uint16_t width =
                picture_archive_detail::read_u16(
                    bytes, cursor + 8u);
            if (lines == 0 || width == 0) {
                throw PictureArchiveError(
                    "palette sequence PICT has a zero dimension");
            }
            const LzsWidths widths{
                picture_archive_detail::read_u8(
                    bytes, cursor + 10u),
                picture_archive_detail::read_u8(
                    bytes, cursor + 11u),
                picture_archive_detail::read_u8(
                    bytes, cursor + 12u),
            };
            const std::size_t decoded_size =
                picture_archive_detail::checked_product(
                    lines, width,
                    "palette-sequence decoded image size");
            const std::size_t payload_offset =
                cursor + kHeaderBytes;
            const ByteView payload(
                bytes.data + payload_offset,
                bytes.size - payload_offset);
            LzsDecodedBlock decoded;
            try {
                decoded = decode_lzs_block(
                    payload, widths, decoded_size);
            } catch (const LzsError& error) {
                throw PictureArchiveError(
                    "palette sequence PICT failed to decode: " +
                    std::string(error.what()));
            }
            const std::size_t packed =
                picture_archive_detail::packed_bytes_for_bits(
                    decoded.stats.consumed_bits);
            if (packed == 0 || packed > payload.size ||
                !picture_archive_detail::zero_tail_padding(
                    payload, decoded.stats.consumed_bits)) {
                throw PictureArchiveError(
                    "palette sequence PICT has invalid byte padding");
            }
            cursor = payload_offset + packed;
            continue;
        }
        throw PictureArchiveError(
            "unsupported palette-sequence tag '" +
            picture_archive_detail::printable_tag(bytes, cursor) +
            "' at byte " + std::to_string(cursor));
    }
    if (result.empty()) {
        throw PictureArchiveError(
            "palette sequence has no CMAP record");
    }
    return result;
}

inline std::vector<std::vector<PicturePaletteColor>>
decode_picture_palette_sequence(
    const std::vector<uint8_t>& bytes) {
    return decode_picture_palette_sequence(ByteView(bytes));
}

} // namespace skyroads
