// Detached ANIM.LZS dirty-rectangle animation decoder.
//
// The archive starts with "ANIM" and a frame count.  One CMAP record supplies
// the shared palette.  Each frame then carries a 16-bit patch count followed
// by that many ordinary PICT/LZS records.  Patch destinations are offsets in
// a 320x200 indexed framebuffer; rows always advance by the VGA pitch, not by
// the patch width.
#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "picture_archive.hpp"

namespace skyroads {

inline constexpr std::size_t kIntroAnimationWidth = 320;
inline constexpr std::size_t kIntroAnimationHeight = 200;
inline constexpr std::size_t kIntroAnimationPixels =
    kIntroAnimationWidth * kIntroAnimationHeight;

struct IntroAnimationFrame {
    std::vector<IndexedPicture> patches;
};

struct IntroAnimation {
    std::vector<PicturePaletteColor> palette;
    std::vector<uint16_t> ega_colors;
    std::vector<IntroAnimationFrame> frames;

    std::size_t patch_count() const {
        std::size_t result = 0;
        for (const IntroAnimationFrame& frame : frames) {
            result += frame.patches.size();
        }
        return result;
    }
};

class IntroAnimationError : public std::runtime_error {
public:
    explicit IntroAnimationError(const std::string& message)
        : std::runtime_error(message) {}
};

namespace intro_animation_detail {

inline uint16_t read_u16(ByteView bytes, std::size_t offset) {
    if (offset > bytes.size || bytes.size - offset < 2u) {
        throw IntroAnimationError(
            "truncated ANIM word at byte " + std::to_string(offset));
    }
    return static_cast<uint16_t>(
        static_cast<uint16_t>(bytes.data[offset]) |
        (static_cast<uint16_t>(bytes.data[offset + 1u]) << 8u));
}

inline bool tag_is(
    ByteView bytes, std::size_t offset,
    char a, char b, char c, char d) {
    return offset <= bytes.size && bytes.size - offset >= 4u &&
        bytes.data[offset] == static_cast<uint8_t>(a) &&
        bytes.data[offset + 1u] == static_cast<uint8_t>(b) &&
        bytes.data[offset + 2u] == static_cast<uint8_t>(c) &&
        bytes.data[offset + 3u] == static_cast<uint8_t>(d);
}

inline std::size_t checked_product(
    std::size_t lhs, std::size_t rhs, const char* field) {
    if (lhs != 0u &&
        rhs > std::numeric_limits<std::size_t>::max() / lhs) {
        throw IntroAnimationError(
            std::string("ANIM ") + field + " overflows size_t");
    }
    return lhs * rhs;
}

inline std::size_t packed_bytes(std::size_t bits) {
    if (bits > std::numeric_limits<std::size_t>::max() - 7u) {
        throw IntroAnimationError(
            "ANIM compressed bit count overflows size_t");
    }
    return (bits + 7u) / 8u;
}

inline void validate_patch_bounds(const IndexedPicture& patch) {
    if (patch.lines == 0u || patch.line_length == 0u) {
        throw IntroAnimationError("ANIM patch has a zero dimension");
    }
    const std::size_t destination = patch.destination_offset;
    const std::size_t final_row =
        static_cast<std::size_t>(patch.lines - 1u);
    if (final_row >
        (std::numeric_limits<std::size_t>::max() - destination) /
            kIntroAnimationWidth) {
        throw IntroAnimationError("ANIM patch destination overflows");
    }
    const std::size_t final_start =
        destination + final_row * kIntroAnimationWidth;
    if (final_start > kIntroAnimationPixels ||
        patch.line_length > kIntroAnimationPixels - final_start) {
        throw IntroAnimationError(
            "ANIM patch exceeds the 320x200 framebuffer");
    }
}

inline IndexedPicture decode_patch(
    ByteView bytes, std::size_t& cursor) {
    if (!tag_is(bytes, cursor, 'P', 'I', 'C', 'T')) {
        throw IntroAnimationError(
            "ANIM frame does not start with a PICT record at byte " +
            std::to_string(cursor));
    }
    constexpr std::size_t kHeaderBytes = 13u;
    if (cursor > bytes.size ||
        kHeaderBytes > bytes.size - cursor) {
        throw IntroAnimationError("ANIM PICT header is truncated");
    }

    IndexedPicture patch;
    patch.destination_offset = read_u16(bytes, cursor + 4u);
    patch.lines = read_u16(bytes, cursor + 6u);
    patch.line_length = read_u16(bytes, cursor + 8u);
    patch.widths = {
        bytes.data[cursor + 10u],
        bytes.data[cursor + 11u],
        bytes.data[cursor + 12u],
    };
    const std::size_t decoded_size = checked_product(
        patch.lines, patch.line_length, "patch size");
    const std::size_t payload_offset = cursor + kHeaderBytes;
    const ByteView payload(
        bytes.data + payload_offset,
        bytes.size - payload_offset);
    LzsDecodedBlock decoded;
    try {
        decoded = decode_lzs_block(
            payload, patch.widths, decoded_size);
    } catch (const LzsError& error) {
        throw IntroAnimationError(
            "ANIM PICT failed to decode: " +
            std::string(error.what()));
    }

    patch.packed_offset = payload_offset;
    patch.packed_bytes = packed_bytes(decoded.stats.consumed_bits);
    if (patch.packed_bytes == 0u ||
        patch.packed_bytes > payload.size ||
        !has_canonical_lzs_padding(
            ByteView(payload.data, patch.packed_bytes),
            decoded.stats.consumed_bits)) {
        throw IntroAnimationError(
            "ANIM PICT has invalid byte padding");
    }
    patch.decode_stats = decoded.stats;
    patch.pixels = std::move(decoded.bytes);
    validate_patch_bounds(patch);
    cursor = payload_offset + patch.packed_bytes;
    return patch;
}

} // namespace intro_animation_detail

inline IntroAnimation decode_intro_animation(ByteView bytes) {
    if (bytes.size != 0u && bytes.data == nullptr) {
        throw IntroAnimationError(
            "non-empty ANIM input has a null data pointer");
    }
    if (bytes.size < 6u ||
        !intro_animation_detail::tag_is(
            bytes, 0u, 'A', 'N', 'I', 'M')) {
        throw IntroAnimationError("ANIM header is missing");
    }
    const uint16_t frame_count =
        intro_animation_detail::read_u16(bytes, 4u);
    if (frame_count == 0u) {
        throw IntroAnimationError("ANIM declares zero frames");
    }

    std::size_t cursor = 6u;
    if (!intro_animation_detail::tag_is(
            bytes, cursor, 'C', 'M', 'A', 'P')) {
        throw IntroAnimationError("ANIM shared CMAP is missing");
    }
    if (bytes.size - cursor < 5u) {
        throw IntroAnimationError("ANIM CMAP header is truncated");
    }
    const uint8_t color_count = bytes.data[cursor + 4u];
    if (color_count == 0u) {
        throw IntroAnimationError("ANIM CMAP has zero colors");
    }
    const std::size_t palette_bytes =
        intro_animation_detail::checked_product(
            color_count, 3u, "palette size");
    const std::size_t ega_bytes =
        intro_animation_detail::checked_product(
            color_count, 2u, "EGA table size");
    const std::size_t cmap_bytes =
        5u + palette_bytes + ega_bytes;
    if (cmap_bytes > bytes.size - cursor) {
        throw IntroAnimationError("ANIM CMAP is truncated");
    }

    IntroAnimation animation;
    animation.palette.reserve(color_count);
    std::size_t palette_cursor = cursor + 5u;
    for (std::size_t index = 0u;
         index != color_count; ++index) {
        const PicturePaletteColor color{
            bytes.data[palette_cursor],
            bytes.data[palette_cursor + 1u],
            bytes.data[palette_cursor + 2u],
        };
        if (color.red > 63u ||
            color.green > 63u ||
            color.blue > 63u) {
            throw IntroAnimationError(
                "ANIM CMAP contains a non-VGA component");
        }
        animation.palette.push_back(color);
        palette_cursor += 3u;
    }
    animation.ega_colors.reserve(color_count);
    for (std::size_t index = 0u;
         index != color_count; ++index) {
        animation.ega_colors.push_back(
            intro_animation_detail::read_u16(
                bytes, palette_cursor));
        palette_cursor += 2u;
    }
    cursor += cmap_bytes;

    animation.frames.reserve(frame_count);
    for (std::size_t frame_index = 0u;
         frame_index != frame_count; ++frame_index) {
        const uint16_t patch_count =
            intro_animation_detail::read_u16(bytes, cursor);
        cursor += 2u;
        IntroAnimationFrame frame;
        frame.patches.reserve(patch_count);
        for (std::size_t patch_index = 0u;
             patch_index != patch_count; ++patch_index) {
            IndexedPicture patch =
                intro_animation_detail::decode_patch(bytes, cursor);
            for (uint8_t pixel : patch.pixels) {
                if (pixel >= color_count) {
                    throw IntroAnimationError(
                        "ANIM patch exceeds its shared palette");
                }
            }
            frame.patches.push_back(std::move(patch));
        }
        animation.frames.push_back(std::move(frame));
    }
    if (cursor != bytes.size) {
        throw IntroAnimationError(
            "ANIM has trailing data after the declared frames");
    }
    return animation;
}

inline IntroAnimation decode_intro_animation(
    const std::vector<uint8_t>& bytes) {
    return decode_intro_animation(ByteView(bytes));
}

inline void paint_intro_animation_patch(
    uint8_t* framebuffer, std::size_t framebuffer_size,
    const IndexedPicture& patch) {
    if (framebuffer == nullptr ||
        framebuffer_size != kIntroAnimationPixels) {
        throw IntroAnimationError(
            "ANIM paint requires one 320x200 framebuffer");
    }
    intro_animation_detail::validate_patch_bounds(patch);
    if (patch.pixels.size() !=
        static_cast<std::size_t>(patch.lines) *
            patch.line_length) {
        throw IntroAnimationError(
            "ANIM patch pixel count differs from its dimensions");
    }
    for (std::size_t row = 0u; row < patch.lines; ++row) {
        const std::size_t destination =
            static_cast<std::size_t>(patch.destination_offset) +
            row * kIntroAnimationWidth;
        const std::size_t source = row * patch.line_length;
        for (std::size_t column = 0u;
             column < patch.line_length; ++column) {
            framebuffer[destination + column] =
                patch.pixels[source + column];
        }
    }
}

inline void paint_intro_animation_frame(
    uint8_t* framebuffer, std::size_t framebuffer_size,
    const IntroAnimationFrame& frame) {
    for (const IndexedPicture& patch : frame.patches) {
        paint_intro_animation_patch(
            framebuffer, framebuffer_size, patch);
    }
}

} // namespace skyroads
