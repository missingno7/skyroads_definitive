// Read-only presentation policy shared by the faithful indexed and enhanced
// GPU paths.  This layer contains no window, input, audio, or graphics API.
#pragma once

#include <cstdint>
#include <memory>

#include "gameplay_scene.hpp"
#include "product_scene_mesh.hpp"

namespace skyroads {

enum class ProductPresentationMode : uint8_t {
    FaithfulIndexed,
    EnhancedGeometry,
};

enum class ProductPixelAspect : uint8_t {
    // Preserve the literal 320:200 pixel grid (8:5 display aspect).
    Square,
    // VGA 320x200 was conventionally displayed on a 4:3 raster: each
    // logical pixel has display width/height 5:6.
    VgaCorrected4x3,
};

// How the 320-pixel world picture behind the 3D road is extended when the
// enhanced view is wider than the original 4:3 frame.
enum class WideBackground : uint8_t {
    Mirror = 0,   // the original picture centred, sides mirrored
    Fill = 1,     // scaled up uniformly to cover the width (top aligned)
    Stretch = 2,  // stretched horizontally to the full width
    Black = 3,    // the original picture centred, black bars at the sides
};

struct ProductViewportRequest {
    int drawable_width = 0;
    int drawable_height = 0;
    ProductPresentationMode mode =
        ProductPresentationMode::FaithfulIndexed;
    ProductPixelAspect pixel_aspect =
        ProductPixelAspect::VgaCorrected4x3;
    bool widescreen = false;
};

struct ProductViewportRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

struct ProductViewportLayout {
    ProductViewportRect output{};
    // Actual rendering area.  Faithful presentation always uses the central
    // logical viewport.  Enhanced widescreen may extend beyond it.
    ProductViewportRect content{};
    // The original logical 320x200 view remains centered and stable even
    // when enhanced presentation exposes additional horizontal scene.
    ProductViewportRect central_logical{};
    double logical_display_aspect = 4.0 / 3.0;
    double content_aspect = 4.0 / 3.0;
    bool uses_extended_sides = false;
};

ProductViewportLayout make_product_viewport_layout(
    const ProductViewportRequest& request);

bool product_uses_faithful_indexed_compatibility(
    const ProductViewportRequest& request);

enum class ProductFieldInterpolation : uint8_t {
    LinearContinuous,
    CurrentTickDiscrete,
};

struct ProductInterpolationContract {
    ProductFieldInterpolation camera_position =
        ProductFieldInterpolation::LinearContinuous;
    ProductFieldInterpolation velocity =
        ProductFieldInterpolation::LinearContinuous;
    ProductFieldInterpolation palette =
        ProductFieldInterpolation::CurrentTickDiscrete;
    ProductFieldInterpolation hud =
        ProductFieldInterpolation::CurrentTickDiscrete;
    ProductFieldInterpolation crash_and_transition =
        ProductFieldInterpolation::CurrentTickDiscrete;
};

constexpr ProductInterpolationContract
product_interpolation_contract() {
    return {};
}

struct ProductPresentationSample {
    double forward_row = 0.0;
    double cross_lane = 0.0;
    double height = 0.0;
    double forward_velocity = 0.0;
    double steering_angle = 0.0;
    double vertical_velocity = 0.0;
    SceneShip discrete_ship{};
    SceneHud hud{};
    SceneTransition transition{};
    GameplayPalette palette{};
    uint64_t previous_tick = 0;
    uint64_t current_tick = 0;
    double alpha = 0.0;
    // How far a palette fade has gone: palette is the game's palette scaled
    // by this (1 = not faded, 0 = black). Colours the renderer adds itself
    // (the ghost's pale tint) are scaled the same way.
    float palette_gain = 1.0f;
};

// Continuous form of the original TREKDAT pseudo-perspective.  These values
// are recovered from the target's projected road spans and the corresponding
// tables, not from a conventional field-of-view camera.  World X/Y use road
// cell units and depth is measured relative to camera_track.
struct ProductRecoveredProjection {
    float camera_track = 0.0f;
    float camera_height = 1.4971649422f;
    float horizon_y = 32.5900849601f;
    float lens_gain = 15.3423662022f;
    float near_bias = 2.545f;
    float vanishing_depth = 7.725f;
    float near_clip = -2.45f;
    // Scales the original central 320-pixel view into an extended widescreen
    // viewport without changing its lens.
    float central_x_scale = 1.0f;
};

struct ProductProjectedPoint {
    float logical_x = 0.0f;
    float logical_y = 0.0f;
    float clip_x = 0.0f;
    float clip_y = 0.0f;
    float clip_z = 0.0f;
};

ProductProjectedPoint project_product_point(
    const ProductRecoveredProjection& projection,
    float world_x,
    float world_y,
    float world_z);

struct ProductPresentationPacket {
    std::shared_ptr<const ProductSceneMesh> mesh;
    ProductPresentationSample sample{};
    ProductViewportLayout viewport{};
    ProductRecoveredProjection projection{};
};

ProductPresentationPacket make_product_presentation_packet(
    std::shared_ptr<const ProductSceneMesh> mesh,
    const GameplayScene& previous,
    const GameplayScene& current,
    double alpha,
    const ProductViewportRequest& viewport);

} // namespace skyroads
