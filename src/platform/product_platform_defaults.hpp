// Platform-selected presentation defaults.  This policy is deliberately
// separate from gameplay, rendering, and persistence: a platform chooses a
// fresh-install default, while an accepted user settings record always wins.
#pragma once

#include "product_runtime_settings.hpp"

namespace skyroads {

enum class ProductRuntimePlatform : uint8_t {
    Desktop,
    Android,
};

inline ProductRuntimeSettings product_runtime_defaults(
    ProductRuntimePlatform platform) {
    ProductRuntimeSettings result;
    if (platform == ProductRuntimePlatform::Android) {
        result.presentation = ProductPresentationMode::EnhancedGeometry;
        result.widescreen = true;
        result.interpolation = true;
    }
    return result;
}

inline ProductRuntimeSettings product_runtime_settings_or_default(
    const ProductRuntimeSettingsLoad& loaded,
    ProductRuntimePlatform platform) {
    return loaded.accepted()
        ? loaded.value
        : product_runtime_defaults(platform);
}

inline void product_force_oracle_runtime_settings(
    ProductRuntimeSettings& settings) {
    settings.presentation = ProductPresentationMode::FaithfulIndexed;
    settings.widescreen = false;
    settings.interpolation = false;
}

} // namespace skyroads
