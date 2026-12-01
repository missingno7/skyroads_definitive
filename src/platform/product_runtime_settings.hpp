// Portable persistence record for presentation-only product settings.
//
// This is intentionally separate from the target-compatible 66-byte
// SKYROADS.CFG.  It never changes gameplay inputs or fixed-tick state.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "product_presentation.hpp"

namespace skyroads {

enum class ProductFrameLimit : uint8_t {
    Display = 0,
    Fps60 = 1,
    Fps120 = 2,
    Fps144 = 3,
    Fps240 = 4,
    Unrestricted = 5,
    // Appended (not inserted) so existing settings records keep decoding.
    Fps165 = 6,
};

// Presentation order for the settings overlay.
inline constexpr ProductFrameLimit kProductFrameLimitOrder[] = {
    ProductFrameLimit::Display, ProductFrameLimit::Fps60,
    ProductFrameLimit::Fps120, ProductFrameLimit::Fps144,
    ProductFrameLimit::Fps165, ProductFrameLimit::Fps240,
    ProductFrameLimit::Unrestricted,
};

inline constexpr double product_frame_limit_hz(
    ProductFrameLimit limit, double display_hz) {
    switch (limit) {
    case ProductFrameLimit::Display:
        return display_hz > 1.0 ? display_hz : 60.0;
    case ProductFrameLimit::Fps60: return 60.0;
    case ProductFrameLimit::Fps120: return 120.0;
    case ProductFrameLimit::Fps144: return 144.0;
    case ProductFrameLimit::Fps165: return 165.0;
    case ProductFrameLimit::Fps240: return 240.0;
    case ProductFrameLimit::Unrestricted: return 0.0;
    }
    return 60.0;
}

struct ProductRuntimeSettings {
    ProductPresentationMode presentation =
        ProductPresentationMode::FaithfulIndexed;
    ProductPixelAspect pixel_aspect =
        ProductPixelAspect::VgaCorrected4x3;
    bool widescreen = false;
    bool interpolation = true;
    ProductFrameLimit frame_limit = ProductFrameLimit::Display;
    bool performance_overlay = false;
    bool stereo = false;
    bool muted = false;

    bool operator==(const ProductRuntimeSettings& other) const {
        return presentation == other.presentation &&
            pixel_aspect == other.pixel_aspect &&
            widescreen == other.widescreen &&
            interpolation == other.interpolation &&
            frame_limit == other.frame_limit &&
            performance_overlay == other.performance_overlay &&
            stereo == other.stereo &&
            muted == other.muted;
    }
};

inline constexpr std::size_t kProductRuntimeSettingsBytes = 10;
inline constexpr std::size_t kProductRuntimeSettingsV1Bytes = 8;

enum class ProductRuntimeSettingsStatus : uint8_t {
    Accepted,
    Missing,
    WrongSize,
    BadMagic,
    UnsupportedVersion,
    ChecksumMismatch,
    InvalidFlags,
};

struct ProductRuntimeSettingsLoad {
    ProductRuntimeSettings value{};
    ProductRuntimeSettingsStatus status =
        ProductRuntimeSettingsStatus::Missing;

    bool accepted() const {
        return status == ProductRuntimeSettingsStatus::Accepted;
    }
};

inline constexpr uint8_t product_runtime_settings_flags(
    const ProductRuntimeSettings& settings) {
    return static_cast<uint8_t>(
        (settings.presentation ==
                 ProductPresentationMode::EnhancedGeometry
             ? 0x01u
             : 0u) |
        (settings.pixel_aspect == ProductPixelAspect::Square
             ? 0x02u
             : 0u) |
        (settings.widescreen ? 0x04u : 0u) |
        (settings.interpolation ? 0x08u : 0u) |
        (settings.stereo ? 0x10u : 0u) |
        (settings.muted ? 0x20u : 0u) |
        (settings.performance_overlay ? 0x40u : 0u));
}

inline constexpr uint8_t product_runtime_settings_v1_checksum(
    uint8_t flags) {
    return static_cast<uint8_t>(
        uint8_t{'S'} ^ uint8_t{'R'} ^ uint8_t{'P'} ^
        uint8_t{'1'} ^ uint8_t{1} ^ flags ^ uint8_t{0xA7});
}

inline constexpr uint8_t product_runtime_settings_checksum(
    uint8_t flags, uint8_t frame_limit) {
    return static_cast<uint8_t>(
        uint8_t{'S'} ^ uint8_t{'R'} ^ uint8_t{'P'} ^
        uint8_t{'1'} ^ uint8_t{2} ^ flags ^ frame_limit ^
        uint8_t{0xA7});
}

inline std::vector<uint8_t> encode_product_runtime_settings(
    const ProductRuntimeSettings& settings) {
    const uint8_t flags =
        product_runtime_settings_flags(settings);
    const uint8_t frame_limit =
        static_cast<uint8_t>(settings.frame_limit);
    return {
        uint8_t{'S'}, uint8_t{'R'}, uint8_t{'P'}, uint8_t{'1'},
        uint8_t{2}, flags, frame_limit,
        product_runtime_settings_checksum(flags, frame_limit),
        uint8_t{0}, uint8_t{0},
    };
}

inline ProductRuntimeSettingsLoad load_product_runtime_settings(
    const uint8_t* bytes, std::size_t size) {
    ProductRuntimeSettingsLoad result;
    if (bytes == nullptr) {
        if (size != 0) {
            throw std::invalid_argument(
                "non-empty runtime settings have a null pointer");
        }
        return result;
    }
    if (size != kProductRuntimeSettingsBytes &&
        size != kProductRuntimeSettingsV1Bytes) {
        result.status =
            ProductRuntimeSettingsStatus::WrongSize;
        return result;
    }
    if (bytes[0] != 'S' || bytes[1] != 'R' ||
        bytes[2] != 'P' || bytes[3] != '1') {
        result.status = ProductRuntimeSettingsStatus::BadMagic;
        return result;
    }
    const uint8_t version = bytes[4];
    if (version != 1 && version != 2) {
        result.status =
            ProductRuntimeSettingsStatus::UnsupportedVersion;
        return result;
    }
    if ((version == 1 && size != kProductRuntimeSettingsV1Bytes) ||
        (version == 2 && size != kProductRuntimeSettingsBytes)) {
        result.status = ProductRuntimeSettingsStatus::WrongSize;
        return result;
    }
    const uint8_t flags = bytes[5];
    const uint8_t allowed_flags = version == 1 ? 0x3Fu : 0x7Fu;
    if ((flags & static_cast<uint8_t>(~allowed_flags)) != 0 ||
        (version == 1 && bytes[7] != 0) ||
        (version == 2 && (bytes[8] != 0 || bytes[9] != 0))) {
        result.status =
            ProductRuntimeSettingsStatus::InvalidFlags;
        return result;
    }
    const uint8_t frame_limit = version == 1 ? 0u : bytes[6];
    if (frame_limit >
        static_cast<uint8_t>(ProductFrameLimit::Fps165)) {
        result.status = ProductRuntimeSettingsStatus::InvalidFlags;
        return result;
    }
    const uint8_t checksum = version == 1 ? bytes[6] : bytes[7];
    const uint8_t expected_checksum = version == 1
        ? product_runtime_settings_v1_checksum(flags)
        : product_runtime_settings_checksum(flags, frame_limit);
    if (checksum != expected_checksum) {
        result.status =
            ProductRuntimeSettingsStatus::ChecksumMismatch;
        return result;
    }
    result.value.presentation =
        (flags & 0x01u) != 0
        ? ProductPresentationMode::EnhancedGeometry
        : ProductPresentationMode::FaithfulIndexed;
    result.value.pixel_aspect =
        (flags & 0x02u) != 0
        ? ProductPixelAspect::Square
        : ProductPixelAspect::VgaCorrected4x3;
    result.value.widescreen = (flags & 0x04u) != 0;
    result.value.interpolation = (flags & 0x08u) != 0;
    result.value.frame_limit =
        static_cast<ProductFrameLimit>(frame_limit);
    result.value.performance_overlay = (flags & 0x40u) != 0;
    result.value.stereo = (flags & 0x10u) != 0;
    result.value.muted = (flags & 0x20u) != 0;
    result.status = ProductRuntimeSettingsStatus::Accepted;
    return result;
}

inline ProductRuntimeSettingsLoad load_product_runtime_settings(
    const std::vector<uint8_t>& bytes) {
    return load_product_runtime_settings(
        bytes.data(), bytes.size());
}

} // namespace skyroads
