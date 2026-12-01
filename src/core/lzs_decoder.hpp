// SkyRoads LZS block decoder.
//
// This is a byte-buffer codec with no file, VM, CPU, or runtime dependency.
// Tokens are read most-significant bit first.  A block's caller supplies both
// its three bit widths and its exact decoded byte count.
#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace skyroads {

struct ByteView {
    const uint8_t* data = nullptr;
    std::size_t size = 0;

    constexpr ByteView() = default;
    constexpr ByteView(const uint8_t* bytes, std::size_t count)
        : data(bytes), size(count) {}

    template <typename Allocator>
    explicit ByteView(const std::vector<uint8_t, Allocator>& bytes)
        : data(bytes.data()), size(bytes.size()) {}
};

struct LzsWidths {
    uint8_t match_length_bits = 0;
    uint8_t near_distance_bits = 0;
    uint8_t far_distance_bits = 0;
};

struct LzsDecodeStats {
    std::size_t consumed_bits = 0;
    std::size_t literal_tokens = 0;
    std::size_t match_tokens = 0;
};

struct LzsDecodedBlock {
    std::vector<uint8_t> bytes;
    LzsDecodeStats stats;
};

class LzsError : public std::runtime_error {
public:
    explicit LzsError(const std::string& message)
        : std::runtime_error(message) {}
};

namespace lzs_detail {

inline void validate_width(const char* name, uint8_t width) {
    // The decoder accumulates fields in uint32_t.  Width zero is not a useful
    // encoding and accepting it would make corrupt headers look valid.
    if (width == 0 || width > 31) {
        throw LzsError(
            std::string("invalid LZS ") + name + " bit width " +
            std::to_string(static_cast<unsigned>(width)));
    }
}

class MsbBitReader {
public:
    explicit MsbBitReader(ByteView input) : input_(input) {
        if (input_.size != 0 && input_.data == nullptr) {
            throw LzsError("non-empty LZS input has a null data pointer");
        }
    }

    uint32_t read(unsigned count) {
        if (count > 32) {
            throw LzsError("LZS bit request exceeds 32 bits");
        }
        if (count > remaining_bits()) {
            throw LzsError(
                "truncated LZS bitstream at bit " +
                std::to_string(bit_position_));
        }

        uint32_t value = 0;
        for (unsigned index = 0; index < count; ++index) {
            const std::size_t byte_index = bit_position_ / 8;
            const unsigned bit_index =
                static_cast<unsigned>(bit_position_ % 8);
            value = static_cast<uint32_t>(
                (value << 1) |
                ((input_.data[byte_index] >> (7u - bit_index)) & 1u));
            ++bit_position_;
        }
        return value;
    }

    std::size_t position() const { return bit_position_; }

private:
    std::size_t remaining_bits() const {
        if (input_.size >
            std::numeric_limits<std::size_t>::max() / 8u) {
            return std::numeric_limits<std::size_t>::max();
        }
        const std::size_t total = input_.size * 8u;
        return bit_position_ <= total ? total - bit_position_ : 0;
    }

    ByteView input_;
    std::size_t bit_position_ = 0;
};

inline std::size_t checked_add(
    std::size_t lhs, std::size_t rhs, const char* field) {
    if (rhs > std::numeric_limits<std::size_t>::max() - lhs) {
        throw LzsError(std::string("LZS ") + field + " overflows size_t");
    }
    return lhs + rhs;
}

} // namespace lzs_detail

inline LzsDecodedBlock decode_lzs_block(
    ByteView payload, LzsWidths widths, std::size_t output_size) {
    lzs_detail::validate_width(
        "match-length", widths.match_length_bits);
    lzs_detail::validate_width(
        "near-distance", widths.near_distance_bits);
    lzs_detail::validate_width(
        "far-distance", widths.far_distance_bits);

    if (widths.near_distance_bits >=
        std::numeric_limits<std::size_t>::digits) {
        throw LzsError("LZS near-distance base overflows size_t");
    }

    LzsDecodedBlock result;
    if (output_size > result.bytes.max_size()) {
        throw LzsError("LZS decoded size exceeds vector capacity");
    }
    result.bytes.reserve(output_size);

    lzs_detail::MsbBitReader reader(payload);
    while (result.bytes.size() < output_size) {
        std::size_t distance = 0;
        if (reader.read(1) == 0) {
            distance = lzs_detail::checked_add(
                static_cast<std::size_t>(
                    reader.read(widths.near_distance_bits)),
                2u, "near distance");
        } else if (reader.read(1) != 0) {
            result.bytes.push_back(
                static_cast<uint8_t>(reader.read(8)));
            ++result.stats.literal_tokens;
            continue;
        } else {
            const std::size_t base =
                std::size_t{1} << widths.near_distance_bits;
            distance = lzs_detail::checked_add(
                static_cast<std::size_t>(
                    reader.read(widths.far_distance_bits)),
                base, "far distance");
            distance = lzs_detail::checked_add(
                distance, 2u, "far distance");
        }

        const std::size_t length = lzs_detail::checked_add(
            static_cast<std::size_t>(
                reader.read(widths.match_length_bits)),
            2u, "match length");
        if (distance > result.bytes.size()) {
            throw LzsError(
                "LZS match distance " + std::to_string(distance) +
                " precedes the decoded prefix of " +
                std::to_string(result.bytes.size()) + " bytes");
        }
        if (length > output_size - result.bytes.size()) {
            throw LzsError(
                "LZS match overruns the declared decoded size");
        }

        // Recompute the source on every byte.  That intentionally permits
        // overlap, which is how an LZ match expands repeated runs.
        for (std::size_t index = 0; index < length; ++index) {
            result.bytes.push_back(
                result.bytes[result.bytes.size() - distance]);
        }
        ++result.stats.match_tokens;
    }

    result.stats.consumed_bits = reader.position();
    return result;
}

inline LzsDecodedBlock decode_lzs_block(
    const std::vector<uint8_t>& payload, LzsWidths widths,
    std::size_t output_size) {
    return decode_lzs_block(ByteView(payload), widths, output_size);
}

// A packed archive record is byte-aligned.  This predicate accepts only the
// unused low bits of its final byte, and only when those bits are zero.
inline bool has_canonical_lzs_padding(
    ByteView payload, std::size_t consumed_bits) {
    if (payload.size >
        std::numeric_limits<std::size_t>::max() / 8u) {
        return false;
    }
    const std::size_t total_bits = payload.size * 8u;
    if (consumed_bits > total_bits) return false;
    const std::size_t unused = total_bits - consumed_bits;
    if (unused > 7u) return false;
    if (unused == 0) return true;
    if (payload.data == nullptr || payload.size == 0) return false;
    const uint8_t mask =
        static_cast<uint8_t>((uint16_t{1} << unused) - 1u);
    return (payload.data[payload.size - 1] & mask) == 0;
}

} // namespace skyroads
