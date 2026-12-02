#include "product_presentation.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace skyroads {
namespace {

ProductViewportRect fit_aspect(
    int width, int height, double aspect) {
    if (width <= 0 || height <= 0 ||
        !std::isfinite(aspect) || aspect <= 0.0) {
        throw std::invalid_argument(
            "product viewport dimensions/aspect are invalid");
    }
    int fitted_width = width;
    int fitted_height = static_cast<int>(
        std::lround(static_cast<double>(width) / aspect));
    if (fitted_height > height) {
        fitted_height = height;
        fitted_width = static_cast<int>(
            std::lround(static_cast<double>(height) * aspect));
    }
    fitted_width = std::max(1, std::min(width, fitted_width));
    fitted_height = std::max(1, std::min(height, fitted_height));
    return {
        (width - fitted_width) / 2,
        (height - fitted_height) / 2,
        fitted_width,
        fitted_height,
    };
}

ProductRecoveredProjection make_recovered_projection(
    const ProductPresentationSample& sample,
    const ProductViewportLayout& viewport) {
    if (viewport.content.width <= 0 ||
        viewport.central_logical.width <= 0) {
        throw std::invalid_argument(
            "product recovered projection viewport is invalid");
    }
    ProductRecoveredProjection projection;
    projection.camera_track =
        static_cast<float>(
            sample.forward_row +
            static_cast<double>(kProductRoadCellDepthOffset) -
            static_cast<double>(kProductOriginalPhaseLag));
    projection.central_x_scale =
        static_cast<float>(viewport.central_logical.width) /
        static_cast<float>(viewport.content.width);
    return projection;
}

} // namespace

ProductProjectedPoint project_product_point(
    const ProductRecoveredProjection& projection,
    float world_x,
    float world_y,
    float world_z) {
    const float depth = world_z - projection.camera_track;
    const float denominator =
        std::max(depth + projection.near_bias, 0.05f);
    const float scale =
        projection.lens_gain *
        std::max(projection.vanishing_depth - depth, 0.0f) /
        denominator;
    const float logical_x = 160.0f + world_x * scale;
    const float logical_y =
        projection.horizon_y +
        (projection.camera_height - world_y) * scale;
    return {
        logical_x,
        logical_y,
        (logical_x / 160.0f - 1.0f) *
            projection.central_x_scale,
        1.0f - logical_y / 100.0f,
        2.0f * (depth - projection.near_clip) /
                (projection.vanishing_depth -
                 projection.near_clip) -
            1.0f,
    };
}

ProductViewportLayout make_product_viewport_layout(
    const ProductViewportRequest& request) {
    if (request.drawable_width <= 0 ||
        request.drawable_height <= 0) {
        throw std::invalid_argument(
            "product drawable dimensions must be positive");
    }
    const double logical_aspect =
        request.pixel_aspect ==
                ProductPixelAspect::VgaCorrected4x3
        ? 4.0 / 3.0
        : static_cast<double>(kFaithfulWidth) /
              static_cast<double>(kFaithfulHeight);
    const ProductViewportRect central = fit_aspect(
        request.drawable_width,
        request.drawable_height,
        logical_aspect);
    const bool extended =
        request.mode == ProductPresentationMode::EnhancedGeometry &&
        request.widescreen &&
        static_cast<double>(request.drawable_width) /
                static_cast<double>(request.drawable_height) >
            logical_aspect;
    const ProductViewportRect content = extended
        ? ProductViewportRect{
              0, 0,
              request.drawable_width,
              request.drawable_height}
        : central;
    return {
        {0, 0, request.drawable_width, request.drawable_height},
        content,
        central,
        logical_aspect,
        static_cast<double>(content.width) /
            static_cast<double>(content.height),
        extended,
    };
}

bool product_uses_faithful_indexed_compatibility(
    const ProductViewportRequest& request) {
    return request.mode ==
               ProductPresentationMode::FaithfulIndexed ||
        (request.drawable_width ==
             static_cast<int>(kFaithfulWidth) &&
         request.drawable_height ==
             static_cast<int>(kFaithfulHeight) &&
         !request.widescreen);
}

ProductPresentationPacket make_product_presentation_packet(
    std::shared_ptr<const ProductSceneMesh> mesh,
    const GameplayScene& previous,
    const GameplayScene& current,
    double alpha,
    const ProductViewportRequest& viewport_request) {
    if (!mesh) {
        throw std::invalid_argument(
            "product presentation requires a scene mesh");
    }
    if (mesh->geometry().get() != previous.geometry().get() ||
        mesh->geometry().get() != current.geometry().get()) {
        throw std::invalid_argument(
            "product mesh and gameplay scenes differ");
    }
    const InterpolatedGameplayScene interpolated =
        interpolate_gameplay_scene(previous, current, alpha);
    ProductPresentationSample sample{
        interpolated.forward_row,
        interpolated.cross_lane,
        interpolated.height,
        interpolated.forward_velocity,
        interpolated.steering_angle,
        interpolated.vertical_velocity,
        interpolated.discrete_ship,
        interpolated.hud,
        interpolated.transition,
        current.palette(),
        interpolated.previous_tick,
        interpolated.current_tick,
        interpolated.alpha,
    };
    const ProductViewportLayout viewport =
        make_product_viewport_layout(viewport_request);
    return {
        std::move(mesh),
        sample,
        viewport,
        make_recovered_projection(sample, viewport),
    };
}

} // namespace skyroads
