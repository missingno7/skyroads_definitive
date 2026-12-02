// Detached decoder for SkyRoads DEMO.REC.
//
// The low-level byte decoder preserves the target's complete bit behavior,
// including the uint16_t wrap used to represent -1.  DemoRecording adds the
// strict shape and canonical-value checks appropriate for the shipped asset.
#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace skyroads {

inline constexpr std::size_t kDemoRecordCount = 6398;
inline constexpr uint32_t kDemoProgressDivisor = 0x0666;
inline constexpr uint8_t kDemoThrottleMask = 0x03;
inline constexpr uint8_t kDemoSteerMask = 0x0C;
inline constexpr uint8_t kDemoJumpMask = 0x10;
inline constexpr uint8_t kDemoReservedMask = 0xE0;

struct DemoByteView {
    const uint8_t* data = nullptr;
    std::size_t size = 0;

    constexpr DemoByteView() = default;
    constexpr DemoByteView(const uint8_t* bytes, std::size_t count)
        : data(bytes), size(count) {}
    explicit DemoByteView(const std::vector<uint8_t>& bytes)
        : data(bytes.data()), size(bytes.size()) {}
};

inline int16_t signed_demo_word(uint16_t word) {
    if (word <= 0x7FFFu) return static_cast<int16_t>(word);
    return static_cast<int16_t>(
        -static_cast<int32_t>(0x10000u - word));
}

struct DecodedDemoControl {
    uint8_t packed = 0;
    uint16_t throttle_word = 0;
    uint16_t steer_word = 0;
    uint16_t jump_word = 0;

    int16_t throttle() const {
        return signed_demo_word(throttle_word);
    }
    int16_t steer() const {
        return signed_demo_word(steer_word);
    }
    bool jump() const { return jump_word != 0; }
};

// This accepts every byte and intentionally ignores bits 5..7, matching the
// target instruction sequence.  Asset validation is the stricter layer below.
inline DecodedDemoControl decode_demo_control_byte(uint8_t packed) {
    const uint16_t throttle_code =
        static_cast<uint16_t>(packed & kDemoThrottleMask);
    const uint16_t steer_code =
        static_cast<uint16_t>((packed & kDemoSteerMask) >> 2);
    return {
        packed,
        static_cast<uint16_t>(throttle_code - 1u),
        static_cast<uint16_t>(steer_code - 1u),
        static_cast<uint16_t>((packed & kDemoJumpMask) >> 4),
    };
}

inline bool is_canonical_demo_control_byte(uint8_t packed) {
    return (packed & kDemoReservedMask) == 0 &&
        (packed & kDemoThrottleMask) != kDemoThrottleMask &&
        (packed & kDemoSteerMask) != kDemoSteerMask;
}

class DemoRecordingError : public std::runtime_error {
public:
    explicit DemoRecordingError(const std::string& message)
        : std::runtime_error(message) {}
};

class DemoRecording {
public:
    static DemoRecording parse(DemoByteView bytes) {
        if (bytes.size != 0 && bytes.data == nullptr) {
            throw DemoRecordingError(
                "non-empty DEMO.REC input has a null data pointer");
        }
        if (bytes.size != kDemoRecordCount) {
            throw DemoRecordingError(
                "DEMO.REC contains " + std::to_string(bytes.size) +
                " records; expected exactly " +
                std::to_string(kDemoRecordCount));
        }

        std::vector<uint8_t> owned(
            bytes.data, bytes.data + bytes.size);
        for (std::size_t index = 0; index < owned.size(); ++index) {
            if (!is_canonical_demo_control_byte(owned[index])) {
                throw DemoRecordingError(
                    "DEMO.REC record " + std::to_string(index) +
                    " has noncanonical packed value " +
                    std::to_string(
                        static_cast<unsigned>(owned[index])));
            }
        }
        return DemoRecording(std::move(owned));
    }

    static DemoRecording parse(std::vector<uint8_t> bytes) {
        if (bytes.size() != kDemoRecordCount) {
            throw DemoRecordingError(
                "DEMO.REC contains " +
                std::to_string(bytes.size()) +
                " records; expected exactly " +
                std::to_string(kDemoRecordCount));
        }
        return parse_records(std::move(bytes));
    }

    // DEMO.REC of the 1992 Cosmonaut 2 beta: it covers that build's shorter
    // attract road (5477 records), and 14 records carry flag bits in the
    // reserved field (0xE5/0xF5). Accept any non-empty recording up to the
    // release length and drop the reserved bits, which the control decode
    // ignores anyway. Throttle/steer values must still be canonical.
    static DemoRecording parse_prerelease(std::vector<uint8_t> bytes) {
        if (bytes.empty() || bytes.size() > kDemoRecordCount) {
            throw DemoRecordingError(
                "DEMO.REC contains " + std::to_string(bytes.size()) +
                " records; expected 1 to " +
                std::to_string(kDemoRecordCount));
        }
        for (uint8_t& packed : bytes) {
            packed = static_cast<uint8_t>(packed & ~kDemoReservedMask);
        }
        return parse_records(std::move(bytes));
    }

    std::size_t size() const { return records_.size(); }

    uint8_t packed_record(std::size_t index) const {
        if (index >= records_.size()) {
            throw std::out_of_range(
                "DEMO.REC record index is out of range");
        }
        return records_[index];
    }

    DecodedDemoControl record(std::size_t index) const {
        return decode_demo_control_byte(packed_record(index));
    }

    std::size_t index_for_progress(uint32_t forward_position) const {
        const uint32_t index =
            forward_position / kDemoProgressDivisor;
        if (index >= records_.size()) {
            throw std::out_of_range(
                "forward position selects a DEMO.REC record "
                "past the end");
        }
        return static_cast<std::size_t>(index);
    }

    DecodedDemoControl record_for_progress(
        uint32_t forward_position) const {
        return record(index_for_progress(forward_position));
    }

private:
    explicit DemoRecording(std::vector<uint8_t> records)
        : records_(std::move(records)) {}

    static DemoRecording parse_records(std::vector<uint8_t> bytes) {
        for (std::size_t index = 0; index < bytes.size(); ++index) {
            if (!is_canonical_demo_control_byte(bytes[index])) {
                throw DemoRecordingError(
                    "DEMO.REC record " + std::to_string(index) +
                    " has noncanonical packed value " +
                    std::to_string(
                        static_cast<unsigned>(bytes[index])));
            }
        }
        return DemoRecording(std::move(bytes));
    }

    std::vector<uint8_t> records_;
};

} // namespace skyroads
