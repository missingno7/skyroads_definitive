// Detached model of the 66-byte SkyRoads configuration/progress record.
//
// The target treats a missing, short, or checksum-mismatched file as an
// all-zero configuration.  The historical loop advances its data pointer
// only once before iterating, so its checksum is a 16-bit wrapping sum of the
// control-device word XORed with each index 1..32.  Silence and progress are
// intentionally outside that weak checksum.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace skyroads {

inline constexpr std::size_t kLevelCount = 30;
inline constexpr std::size_t kOriginalConfigWordCount =
    3 + kLevelCount;
inline constexpr std::size_t kOriginalConfigBytes =
    kOriginalConfigWordCount * sizeof(uint16_t);

enum class ConfigControlDevice : uint16_t {
    Keyboard = 0,
    Joystick = 1,
    Mouse = 2,
    Demo = 3,
};

struct OriginalConfig {
    // Raw words are retained because the target checksum accepts values
    // outside the menu-generated range.
    uint16_t control_device = 0;
    uint16_t silence = 0;
    std::array<uint16_t, kLevelCount> road_completed{};

    bool muted() const { return silence != 0; }

    std::size_t completed_level_count() const {
        std::size_t result = 0;
        for (uint16_t value : road_completed) {
            if (value != 0) ++result;
        }
        return result;
    }

    void record_completion(std::size_t level) {
        if (level >= road_completed.size()) {
            throw std::out_of_range(
                "product level is out of range");
        }
        road_completed[level] = static_cast<uint16_t>(
            road_completed[level] + 1u);
    }

    bool operator==(const OriginalConfig& other) const {
        return control_device == other.control_device &&
            silence == other.silence &&
            road_completed == other.road_completed;
    }
};

enum class OriginalConfigLoadStatus : uint8_t {
    Accepted,
    Missing,
    WrongSize,
    ChecksumMismatch,
};

struct OriginalConfigLoad {
    OriginalConfig value{};
    OriginalConfigLoadStatus status =
        OriginalConfigLoadStatus::Missing;
    uint16_t stored_checksum = 0;
    uint16_t computed_checksum = 0;

    bool accepted() const {
        return status == OriginalConfigLoadStatus::Accepted;
    }
};

namespace original_config_detail {

inline uint16_t read_u16(
    const uint8_t* bytes, std::size_t offset) {
    return static_cast<uint16_t>(
        static_cast<uint16_t>(bytes[offset]) |
        (static_cast<uint16_t>(bytes[offset + 1]) << 8));
}

inline void append_u16(
    std::vector<uint8_t>& bytes, uint16_t value) {
    bytes.push_back(static_cast<uint8_t>(value));
    bytes.push_back(static_cast<uint8_t>(value >> 8));
}

} // namespace original_config_detail

inline uint16_t original_config_checksum(
    const OriginalConfig& config) {
    uint16_t checksum = 0;
    for (uint16_t index = 1;
         index < kOriginalConfigWordCount; ++index) {
        checksum = static_cast<uint16_t>(
            checksum +
            static_cast<uint16_t>(
                config.control_device ^ index));
    }
    return checksum;
}

inline std::vector<uint8_t> encode_original_config(
    const OriginalConfig& config) {
    std::vector<uint8_t> bytes;
    bytes.reserve(kOriginalConfigBytes);
    original_config_detail::append_u16(
        bytes, original_config_checksum(config));
    original_config_detail::append_u16(
        bytes, config.control_device);
    original_config_detail::append_u16(
        bytes, config.silence);
    for (uint16_t value : config.road_completed) {
        original_config_detail::append_u16(bytes, value);
    }
    return bytes;
}

// A null pointer with size zero represents a missing file.  This mirrors the
// target's fallback without forcing the semantic layer to perform file I/O.
inline OriginalConfigLoad load_original_config(
    const uint8_t* bytes, std::size_t size) {
    OriginalConfigLoad result;
    if (bytes == nullptr) {
        if (size != 0) {
            throw std::invalid_argument(
                "non-empty product config has a null pointer");
        }
        result.status = OriginalConfigLoadStatus::Missing;
        return result;
    }
    if (size != kOriginalConfigBytes) {
        result.status = OriginalConfigLoadStatus::WrongSize;
        return result;
    }

    result.stored_checksum =
        original_config_detail::read_u16(bytes, 0);
    result.value.control_device =
        original_config_detail::read_u16(bytes, 2);
    result.value.silence =
        original_config_detail::read_u16(bytes, 4);
    for (std::size_t level = 0;
         level < result.value.road_completed.size(); ++level) {
        result.value.road_completed[level] =
            original_config_detail::read_u16(
                bytes, 6u + level * 2u);
    }
    result.computed_checksum =
        original_config_checksum(result.value);
    if (result.stored_checksum != result.computed_checksum) {
        result.value = OriginalConfig{};
        result.status =
            OriginalConfigLoadStatus::ChecksumMismatch;
        return result;
    }
    result.status = OriginalConfigLoadStatus::Accepted;
    return result;
}

inline OriginalConfigLoad load_original_config(
    const std::vector<uint8_t>& bytes) {
    return load_original_config(bytes.data(), bytes.size());
}

} // namespace skyroads
