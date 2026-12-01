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
#include <string>
#include <utility>
#include <vector>

namespace skyroads {

inline constexpr std::size_t kProductLevelCount = 30;
inline constexpr std::size_t kProductConfigWordCount =
    3 + kProductLevelCount;
inline constexpr std::size_t kProductConfigBytes =
    kProductConfigWordCount * sizeof(uint16_t);

enum class ProductControlDevice : uint16_t {
    Keyboard = 0,
    Joystick = 1,
    Mouse = 2,
    Demo = 3,
};

struct ProductConfig {
    // Raw words are retained because the target checksum accepts values
    // outside the menu-generated range.
    uint16_t control_device = 0;
    uint16_t silence = 0;
    std::array<uint16_t, kProductLevelCount> road_completed{};

    bool muted() const { return silence != 0; }

    std::size_t completed_level_count() const {
        std::size_t result = 0;
        for (uint16_t value : road_completed) {
            if (value != 0) ++result;
        }
        return result;
    }

    bool level_completed(std::size_t level) const {
        if (level >= road_completed.size()) {
            throw std::out_of_range(
                "product level is out of range");
        }
        return road_completed[level] != 0;
    }

    void record_completion(std::size_t level) {
        if (level >= road_completed.size()) {
            throw std::out_of_range(
                "product level is out of range");
        }
        road_completed[level] = static_cast<uint16_t>(
            road_completed[level] + 1u);
    }

    bool operator==(const ProductConfig& other) const {
        return control_device == other.control_device &&
            silence == other.silence &&
            road_completed == other.road_completed;
    }
};

enum class ProductConfigLoadStatus : uint8_t {
    Accepted,
    Missing,
    WrongSize,
    ChecksumMismatch,
};

struct ProductConfigLoad {
    ProductConfig value{};
    ProductConfigLoadStatus status =
        ProductConfigLoadStatus::Missing;
    uint16_t stored_checksum = 0;
    uint16_t computed_checksum = 0;

    bool accepted() const {
        return status == ProductConfigLoadStatus::Accepted;
    }
};

namespace product_config_detail {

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

} // namespace product_config_detail

inline uint16_t product_config_checksum(
    const ProductConfig& config) {
    uint16_t checksum = 0;
    for (uint16_t index = 1;
         index < kProductConfigWordCount; ++index) {
        checksum = static_cast<uint16_t>(
            checksum +
            static_cast<uint16_t>(
                config.control_device ^ index));
    }
    return checksum;
}

inline std::vector<uint8_t> encode_product_config(
    const ProductConfig& config) {
    std::vector<uint8_t> bytes;
    bytes.reserve(kProductConfigBytes);
    product_config_detail::append_u16(
        bytes, product_config_checksum(config));
    product_config_detail::append_u16(
        bytes, config.control_device);
    product_config_detail::append_u16(
        bytes, config.silence);
    for (uint16_t value : config.road_completed) {
        product_config_detail::append_u16(bytes, value);
    }
    return bytes;
}

// A null pointer with size zero represents a missing file.  This mirrors the
// target's fallback without forcing the semantic layer to perform file I/O.
inline ProductConfigLoad load_product_config(
    const uint8_t* bytes, std::size_t size) {
    ProductConfigLoad result;
    if (bytes == nullptr) {
        if (size != 0) {
            throw std::invalid_argument(
                "non-empty product config has a null pointer");
        }
        result.status = ProductConfigLoadStatus::Missing;
        return result;
    }
    if (size != kProductConfigBytes) {
        result.status = ProductConfigLoadStatus::WrongSize;
        return result;
    }

    result.stored_checksum =
        product_config_detail::read_u16(bytes, 0);
    result.value.control_device =
        product_config_detail::read_u16(bytes, 2);
    result.value.silence =
        product_config_detail::read_u16(bytes, 4);
    for (std::size_t level = 0;
         level < result.value.road_completed.size(); ++level) {
        result.value.road_completed[level] =
            product_config_detail::read_u16(
                bytes, 6u + level * 2u);
    }
    result.computed_checksum =
        product_config_checksum(result.value);
    if (result.stored_checksum != result.computed_checksum) {
        result.value = ProductConfig{};
        result.status =
            ProductConfigLoadStatus::ChecksumMismatch;
        return result;
    }
    result.status = ProductConfigLoadStatus::Accepted;
    return result;
}

inline ProductConfigLoad load_product_config(
    const std::vector<uint8_t>& bytes) {
    return load_product_config(bytes.data(), bytes.size());
}

enum class ProductResourceStage : uint8_t {
    Startup,
    Menu,
    GameplayShared,
    WorldOnDemand,
    MutableUserData,
};

struct ProductResourceSpec {
    const char* name = nullptr;
    ProductResourceStage stage = ProductResourceStage::Startup;
    bool required_for_full_product = true;
    bool mutable_user_data = false;
};

// Target-observed runtime names.  LOGO.PCX, documentation, and the executable
// itself are distribution files rather than data opened by this product flow.
inline constexpr std::array<ProductResourceSpec, 28>
    kProductResourceManifest{{
        {"ANIM.LZS", ProductResourceStage::Startup, true, false},
        {"INTRO.LZS", ProductResourceStage::Startup, true, false},
        {"INTRO.SND", ProductResourceStage::Startup, true, false},
        {"MUZAX.LZS", ProductResourceStage::Startup, true, false},
        {"DEMO.REC", ProductResourceStage::Startup, true, false},
        {"ROADS.LZS", ProductResourceStage::Startup, true, false},
        {"TREKDAT.LZS", ProductResourceStage::Startup, true, false},
        {"MAINMENU.LZS", ProductResourceStage::Menu, true, false},
        {"SETMENU.LZS", ProductResourceStage::Menu, true, false},
        {"HELPMENU.LZS", ProductResourceStage::Menu, true, false},
        {"GOMENU.LZS", ProductResourceStage::Menu, true, false},
        {"CARS.LZS", ProductResourceStage::GameplayShared, true, false},
        {"DASHBRD.LZS", ProductResourceStage::GameplayShared, true, false},
        {"SFX.SND", ProductResourceStage::GameplayShared, true, false},
        {"SPEED.DAT", ProductResourceStage::GameplayShared, true, false},
        {"OXY_DISP.DAT", ProductResourceStage::GameplayShared, true, false},
        {"FUL_DISP.DAT", ProductResourceStage::GameplayShared, true, false},
        {"WORLD0.LZS", ProductResourceStage::WorldOnDemand, true, false},
        {"WORLD1.LZS", ProductResourceStage::WorldOnDemand, true, false},
        {"WORLD2.LZS", ProductResourceStage::WorldOnDemand, true, false},
        {"WORLD3.LZS", ProductResourceStage::WorldOnDemand, true, false},
        {"WORLD4.LZS", ProductResourceStage::WorldOnDemand, true, false},
        {"WORLD5.LZS", ProductResourceStage::WorldOnDemand, true, false},
        {"WORLD6.LZS", ProductResourceStage::WorldOnDemand, true, false},
        {"WORLD7.LZS", ProductResourceStage::WorldOnDemand, true, false},
        {"WORLD8.LZS", ProductResourceStage::WorldOnDemand, true, false},
        {"WORLD9.LZS", ProductResourceStage::WorldOnDemand, true, false},
        {"SKYROADS.CFG", ProductResourceStage::MutableUserData, false, true},
    }};

inline const ProductResourceSpec* find_product_resource(
    const std::string& name) {
    for (const ProductResourceSpec& resource :
         kProductResourceManifest) {
        if (name == resource.name) return &resource;
    }
    return nullptr;
}

} // namespace skyroads
