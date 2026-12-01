#include "product_scene_mesh.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace skyroads {
namespace {

// The original renderer does not light polygons. It maps a logical face
// selector through one of two asymmetric tables according to the direction
// of the display-list pass. These are the recovered table results used by
// the faithful rasterizer.
uint8_t resolved_face_selector(uint8_t selector, bool backward) {
    if (selector <= 30) return selector;
    if (selector <= 45) {
        return backward
            ? static_cast<uint8_t>(selector + 15)
            : selector;
    }
    if (selector <= 60) return backward ? 0 : selector;
    switch (selector) {
    case 61:
    case 62:
    case 65:
    case 66:
    case 67:
        return selector;
    case 63:
        return backward ? 64 : 63;
    case 64:
        return backward ? 0 : 64;
    case 68:
        return backward ? 70 : 71;
    case 69:
        return backward ? 69 : 70;
    case 70:
        return backward ? 68 : 69;
    case 71:
        return backward ? 69 : 68;
    case 72:
        return backward ? 70 : 69;
    case 73:
        return backward ? 71 : 70;
    default:
        throw std::out_of_range(
            "product mesh face selector is out of range");
    }
}

} // namespace

class ProductSceneMeshBuilder {
public:
    explicit ProductSceneMeshBuilder(
        std::shared_ptr<const DecodedLevelGeometry> geometry)
        : geometry_(std::move(geometry)) {
        if (!geometry_) {
            throw std::invalid_argument(
                "product mesh requires decoded level geometry");
        }
        vertices_.reserve(geometry_->cells().size() * 20u);
        indices_.reserve(geometry_->cells().size() * 30u);
        ranges_.reserve(geometry_->cells().size());
    }

    std::shared_ptr<const ProductSceneMesh> build() {
        // Geometry/material policy revision. Keep cached mesh identities from
        // surviving a renderer update with different recovered selector
        // semantics.
        hash_u64(UINT64_C(0x534B59524D455348));
        hash_u64(10);
        hash_u64(static_cast<uint64_t>(geometry_->playable_level()));
        hash_u64(static_cast<uint64_t>(geometry_->archive_index()));
        hash_u64(static_cast<uint64_t>(geometry_->rows()));
        for (const RoadCellGeometry& cell : geometry_->cells()) {
            hash_cell(cell);
            if (cell.raw == 0) continue;
            const uint32_t first = checked_size(indices_.size());
            ++structure_cells_[static_cast<std::size_t>(cell.structure)];
            append_cell(cell);
            const uint32_t end = checked_size(indices_.size());
            ranges_.push_back({
                cell.stable_id,
                cell.structure,
                first,
                static_cast<uint32_t>(end - first),
            });
        }
        if (vertices_.empty() || indices_.empty()) {
            throw std::invalid_argument(
                "product mesh contains no visible geometry");
        }
        return std::shared_ptr<const ProductSceneMesh>(
            new ProductSceneMesh(
                geometry_,
                hash_,
                std::move(vertices_),
                std::move(indices_),
                std::move(ranges_),
                structure_cells_,
                role_faces_));
    }

private:
    static uint32_t checked_size(std::size_t value) {
        if (value >
            static_cast<std::size_t>(
                std::numeric_limits<uint32_t>::max())) {
            throw std::overflow_error(
                "product mesh exceeds 32-bit GLES index range");
        }
        return static_cast<uint32_t>(value);
    }

    void hash_byte(uint8_t value) {
        hash_ ^= value;
        hash_ *= UINT64_C(1099511628211);
    }

    void hash_u16(uint16_t value) {
        hash_byte(static_cast<uint8_t>(value));
        hash_byte(static_cast<uint8_t>(value >> 8));
    }

    void hash_u64(uint64_t value) {
        for (unsigned shift = 0; shift < 64; shift += 8) {
            hash_byte(static_cast<uint8_t>(value >> shift));
        }
    }

    void hash_cell(const RoadCellGeometry& cell) {
        hash_u64(cell.stable_id);
        hash_u16(cell.raw);
        hash_byte(static_cast<uint8_t>(cell.structure));
        hash_byte(cell.material.deck);
        hash_byte(cell.material.exposed_side);
        hash_byte(cell.material.exposed_front);
        hash_byte(cell.material.raised_roof);
        hash_byte(cell.material.raised_side);
        hash_byte(cell.material.raised_front);
        hash_byte(cell.material.interior);
    }

    void append_quad(
        const RoadCellGeometry& cell,
        RoadFaceRole role,
        std::array<float, 3> a,
        std::array<float, 3> b,
        std::array<float, 3> c,
        std::array<float, 3> d) {
        append_quad_with_material(
            cell, role, cell.material.for_role(role),
            a, b, c, d);
    }

    void append_quad_with_material(
        const RoadCellGeometry& cell,
        RoadFaceRole role,
        uint8_t material,
        std::array<float, 3> a,
        std::array<float, 3> b,
        std::array<float, 3> c,
        std::array<float, 3> d) {
        const uint32_t base = checked_size(vertices_.size());
        const uint32_t low =
            static_cast<uint32_t>(cell.stable_id);
        const uint32_t high =
            static_cast<uint32_t>(cell.stable_id >> 32);
        const uint32_t role_value = static_cast<uint32_t>(role);
        vertices_.push_back({
            a[0], a[1], a[2], material, role_value, low, high});
        vertices_.push_back({
            b[0], b[1], b[2], material, role_value, low, high});
        vertices_.push_back({
            c[0], c[1], c[2], material, role_value, low, high});
        vertices_.push_back({
            d[0], d[1], d[2], material, role_value, low, high});
        indices_.insert(
            indices_.end(),
            {base, base + 1u, base + 2u,
             base, base + 2u, base + 3u});
        ++role_faces_[static_cast<std::size_t>(role)];
    }

    void append_deck(
        const RoadCellGeometry& cell,
        float x0, float x1, float z0, float z1,
        bool tunnel_entrance) {
        if (!cell.has_deck()) return;
        std::array<float, 3> depths{{z0, z1, z1}};
        std::size_t depth_count = 2;
        if (tunnel_entrance &&
            (cell.structure == RoadStructure::HalfTunnel ||
             cell.structure == RoadStructure::FullTunnel)) {
            // The recovered carved entrance has a second depth plane one
            // reveal-width behind the common row+0.10 deck edge. Splitting
            // the deck here shares vertices with the aperture floor and
            // removes the false thick strip/T-junction at the threshold.
            depths[1] = z0 + kProductTunnelRevealDepth;
            depths[2] = z1;
            depth_count = 3;
        }
        for (std::size_t depth = 1;
             depth < depth_count; ++depth) {
            const float near = depths[depth - 1];
            const float far = depths[depth];
            append_quad(
                cell, RoadFaceRole::Deck,
                {x0, 0.0f, near}, {x0, 0.0f, far},
                {x1, 0.0f, far}, {x1, 0.0f, near});
            append_quad_with_material(
                cell, RoadFaceRole::ExposedSide,
                resolved_face_selector(
                    static_cast<uint8_t>(
                        cell.material.deck + 30),
                    true),
                {x0, -kProductDeckThickness, near},
                {x0, 0.0f, near},
                {x0, 0.0f, far},
                {x0, -kProductDeckThickness, far});
            append_quad_with_material(
                cell, RoadFaceRole::ExposedSide,
                resolved_face_selector(
                    static_cast<uint8_t>(
                        cell.material.deck + 30),
                    false),
                {x1, -kProductDeckThickness, far},
                {x1, 0.0f, far},
                {x1, 0.0f, near},
                {x1, -kProductDeckThickness, near});
        }
        append_quad(
            cell, RoadFaceRole::ExposedFront,
            {x0, -kProductDeckThickness, z0},
            {x1, -kProductDeckThickness, z0},
            {x1, 0.0f, z0},
            {x0, 0.0f, z0});
    }

    static std::array<float, 2> arch_point(
        float center,
        float spring,
        float half_width,
        float arch_height,
        int index,
        int segments) {
        constexpr float pi = 3.14159265358979323846f;
        const float angle =
            pi - pi * static_cast<float>(index) /
                static_cast<float>(segments);
        return {
            center + half_width * std::cos(angle),
            spring + arch_height * std::sin(angle),
        };
    }

    void append_exposed_tube(
        const RoadCellGeometry& cell,
        float x0, float x1, float z0, float z1,
        bool entrance) {
        constexpr int segments = 12;
        const float center = (x0 + x1) * 0.5f;
        const float front_z = z0 + kProductRoadCellDepthOffset;
        const float far_z = z1 + kProductRoadCellDepthOffset;
        for (int segment = 0; segment < segments; ++segment) {
            const auto outer_a = arch_point(
                center, 0.0f, 0.5f,
                kProductTubeOuterHeight, segment, segments);
            const auto outer_b = arch_point(
                center, 0.0f, 0.5f,
                kProductTubeOuterHeight, segment + 1, segments);
            const auto inner_a = arch_point(
                center, 0.0f, kProductTubeInnerHalfWidth,
                kProductTubeInnerHeight, segment, segments);
            const auto inner_b = arch_point(
                center, 0.0f, kProductTubeInnerHalfWidth,
                kProductTubeInnerHeight, segment + 1, segments);
            bool facet_backward = cell.lane > 3;
            uint8_t shade = 0;
            if (cell.lane == 3) {
                facet_backward = segment >= segments / 2;
                const int half_step = !facet_backward
                    ? segment
                    : segments - 1 - segment;
                shade = static_cast<uint8_t>(
                    69 + (half_step >= segments / 4 ? 1 : 0));
            } else {
                const int shade_step = facet_backward
                    ? segments - 1 - segment
                    : segment;
                shade = static_cast<uint8_t>(
                    68 + std::min(5, shade_step * 6 / segments));
            }
            append_quad_with_material(
                cell, RoadFaceRole::RaisedRoof,
                resolved_face_selector(shade, facet_backward),
                {outer_a[0], outer_a[1], front_z},
                {outer_b[0], outer_b[1], front_z},
                {outer_b[0], outer_b[1], far_z},
                {outer_a[0], outer_a[1], far_z});
            if (entrance) {
                // makeroad.c's Inside element (patched to selector 67 by
                // the type-1 handler) is the longitudinal small-ellipse
                // surface from the entrance cross-section to the far one.
                // It is not a guessed shallow throat.
                append_quad_with_material(
                    cell, RoadFaceRole::Interior,
                    resolved_face_selector(67, facet_backward),
                    {inner_a[0], inner_a[1], front_z},
                    {inner_a[0], inner_a[1], far_z},
                    {inner_b[0], inner_b[1], far_z},
                    {inner_b[0], inner_b[1], front_z});
                // TunnelFrontLeft/Right are the two halves of one selector-66
                // annulus at the entrance plane.
                append_quad_with_material(
                    cell, RoadFaceRole::RaisedFront,
                    resolved_face_selector(66, facet_backward),
                    {outer_a[0], outer_a[1], front_z},
                    {inner_a[0], inner_a[1], front_z},
                    {inner_b[0], inner_b[1], front_z},
                    {outer_b[0], outer_b[1], front_z});
            }
        }
    }

    void append_carved_tunnel(
        const RoadCellGeometry& cell,
        float x0, float x1, float z0, float z1,
        float height, bool entrance, bool exit) {
        constexpr int segments = 12;
        const float center = (x0 + x1) * 0.5f;
        // A carved tunnel occupies the same recovered row interval as its
        // plate and raised-block neighbours.  Keeping only its entrance at
        // row + offset while ending it at raw row + 1 made that first cube
        // 0.9 cells deep and created a visible gap at every tunnel join.
        const float front_z =
            z0 + kProductRoadCellDepthOffset;
        const float back_z =
            z1 + kProductRoadCellDepthOffset;
        const float passage_z = entrance
            ? front_z + kProductTunnelRevealDepth
            : front_z;
        const float left =
            center - kProductTunnelOpeningHalfWidth;
        const float right =
            center + kProductTunnelOpeningHalfWidth;

        append_quad(
            cell, RoadFaceRole::RaisedRoof,
            {x0, height, front_z}, {x1, height, front_z},
            {x1, height, back_z}, {x0, height, back_z});
        append_quad_with_material(
            cell, RoadFaceRole::RaisedSide,
            resolved_face_selector(63, true),
            {x0, 0.0f, back_z}, {x0, 0.0f, front_z},
            {x0, std::min(height, kProductHalfStructureHeight), front_z},
            {x0, std::min(height, kProductHalfStructureHeight), back_z});
        append_quad_with_material(
            cell, RoadFaceRole::RaisedSide,
            resolved_face_selector(63, false),
            {x1, 0.0f, front_z}, {x1, 0.0f, back_z},
            {x1, std::min(height, kProductHalfStructureHeight), back_z},
            {x1, std::min(height, kProductHalfStructureHeight), front_z});
        if (height > kProductHalfStructureHeight) {
            append_quad_with_material(
                cell, RoadFaceRole::RaisedSide,
                resolved_face_selector(63, true),
                {x0, kProductHalfStructureHeight, back_z},
                {x0, kProductHalfStructureHeight, front_z},
                {x0, height, front_z}, {x0, height, back_z});
            append_quad_with_material(
                cell, RoadFaceRole::RaisedSide,
                resolved_face_selector(63, false),
                {x1, kProductHalfStructureHeight, front_z},
                {x1, kProductHalfStructureHeight, back_z},
                {x1, height, back_z}, {x1, height, front_z});
        }

        const auto tunnel_tiers_at = [&](int row) {
            if (row < 0 ||
                row >= static_cast<int>(geometry_->rows())) {
                return 0;
            }
            const RoadStructure structure = geometry_->at(
                static_cast<std::size_t>(row), cell.lane).structure;
            if (structure == RoadStructure::HalfTunnel) return 1;
            if (structure == RoadStructure::FullTunnel) return 2;
            return 0;
        };
        const int current_tiers =
            cell.structure == RoadStructure::FullTunnel ? 2 : 1;
        const int previous_tunnel_tiers = tunnel_tiers_at(
            static_cast<int>(cell.row) - 1);
        const int next_tunnel_tiers = tunnel_tiers_at(
            static_cast<int>(cell.row) + 1);
        const auto append_height_step = [&](float z, bool reverse) {
            const float lower = kProductHalfStructureHeight;
            if (reverse) {
                append_quad_with_material(
                    cell, RoadFaceRole::RaisedFront,
                    resolved_face_selector(62, false),
                    {x1, lower, z}, {x1, height, z},
                    {x0, height, z}, {x0, lower, z});
            } else {
                append_quad_with_material(
                    cell, RoadFaceRole::RaisedFront,
                    resolved_face_selector(62, false),
                    {x0, lower, z}, {x0, height, z},
                    {x1, height, z}, {x1, lower, z});
            }
        };
        if (current_tiers == 2 && previous_tunnel_tiers == 1) {
            append_height_step(front_z, false);
        }
        if (current_tiers == 2 && next_tunnel_tiers == 1) {
            append_height_step(back_z, true);
        }

        const auto append_end = [&](float z, bool reverse) {
            const float lower_top =
                std::min(height, kProductHalfStructureHeight);
            const auto quad = [&](std::array<float, 3> a,
                                  std::array<float, 3> b,
                                  std::array<float, 3> c,
                                  std::array<float, 3> d) {
                if (reverse) {
                    append_quad_with_material(
                        cell, RoadFaceRole::RaisedFront,
                        resolved_face_selector(62, false),
                        d, c, b, a);
                } else {
                    append_quad_with_material(
                        cell, RoadFaceRole::RaisedFront,
                        resolved_face_selector(62, false),
                        a, b, c, d);
                }
            };
            quad(
                {x0, 0.0f, z}, {left, 0.0f, z},
                {left, lower_top, z}, {x0, lower_top, z});
            quad(
                {right, 0.0f, z}, {x1, 0.0f, z},
                {x1, lower_top, z}, {right, lower_top, z});
            for (int segment = 0;
                 segment < segments; ++segment) {
                const auto a = arch_point(
                    center, kProductTunnelOpeningSpring,
                    kProductTunnelOpeningHalfWidth,
                    kProductTunnelOpeningArchHeight,
                    segment, segments);
                const auto b = arch_point(
                    center, kProductTunnelOpeningSpring,
                    kProductTunnelOpeningHalfWidth,
                    kProductTunnelOpeningArchHeight,
                    segment + 1, segments);
                quad(
                    {a[0], a[1], z}, {b[0], b[1], z},
                    {b[0], lower_top, z},
                    {a[0], lower_top, z});
            }
            if (height > lower_top) {
                quad(
                    {x0, lower_top, z}, {x1, lower_top, z},
                    {x1, height, z}, {x0, height, z});
            }
        };
        if (entrance) append_end(front_z, false);
        if (exit) append_end(back_z, true);

        if (entrance) {
            append_quad_with_material(
                cell, RoadFaceRole::Interior,
                resolved_face_selector(65, false),
                {left, 0.0f, front_z},
                {left, kProductTunnelOpeningSpring, front_z},
                {left, kProductTunnelOpeningSpring, passage_z},
                {left, 0.0f, passage_z});
            append_quad_with_material(
                cell, RoadFaceRole::Interior,
                resolved_face_selector(65, false),
                {right, kProductTunnelOpeningSpring, front_z},
                {right, 0.0f, front_z},
                {right, 0.0f, passage_z},
                {right, kProductTunnelOpeningSpring, passage_z});
            for (int segment = 0; segment < segments; ++segment) {
                const auto a = arch_point(
                    center, kProductTunnelOpeningSpring,
                    kProductTunnelOpeningHalfWidth,
                    kProductTunnelOpeningArchHeight,
                    segment, segments);
                const auto b = arch_point(
                    center, kProductTunnelOpeningSpring,
                    kProductTunnelOpeningHalfWidth,
                    kProductTunnelOpeningArchHeight,
                    segment + 1, segments);
                append_quad_with_material(
                    cell, RoadFaceRole::Interior,
                    resolved_face_selector(65, false),
                    {a[0], a[1], front_z},
                    {a[0], a[1], passage_z},
                    {b[0], b[1], passage_z},
                    {b[0], b[1], front_z});
            }
        }

        append_quad_with_material(
            cell, RoadFaceRole::Interior,
            resolved_face_selector(62, false),
            {left, 0.0f, passage_z},
            {left, kProductTunnelOpeningSpring, passage_z},
            {left, kProductTunnelOpeningSpring, back_z},
            {left, 0.0f, back_z});
        append_quad_with_material(
            cell, RoadFaceRole::Interior,
            resolved_face_selector(62, false),
            {right, kProductTunnelOpeningSpring, passage_z},
            {right, 0.0f, passage_z},
            {right, 0.0f, back_z},
            {right, kProductTunnelOpeningSpring, back_z});
        for (int segment = 0; segment < segments; ++segment) {
            const auto a = arch_point(
                center, kProductTunnelOpeningSpring,
                kProductTunnelOpeningHalfWidth,
                kProductTunnelOpeningArchHeight,
                segment, segments);
            const auto b = arch_point(
                center, kProductTunnelOpeningSpring,
                kProductTunnelOpeningHalfWidth,
                kProductTunnelOpeningArchHeight,
                segment + 1, segments);
            append_quad_with_material(
                cell, RoadFaceRole::Interior,
                resolved_face_selector(62, false),
                {a[0], a[1], passage_z},
                {a[0], a[1], back_z},
                {b[0], b[1], back_z},
                {b[0], b[1], passage_z});
        }
    }

    bool same_tunnel_family(
        const RoadCellGeometry& cell,
        int row_offset) const {
        const int row = static_cast<int>(cell.row) + row_offset;
        if (row < 0 ||
            row >= static_cast<int>(geometry_->rows())) {
            return false;
        }
        const RoadStructure other =
            geometry_->at(
                static_cast<std::size_t>(row),
                cell.lane).structure;
        if (cell.structure == RoadStructure::Tube) {
            return other == RoadStructure::Tube;
        }
        const bool cell_carved =
            cell.structure == RoadStructure::HalfTunnel ||
            cell.structure == RoadStructure::FullTunnel;
        const bool other_carved =
            other == RoadStructure::HalfTunnel ||
            other == RoadStructure::FullTunnel;
        return cell_carved && other_carved;
    }

    int raised_tiers(int row, int lane) const {
        if (row < 0 ||
            row >= static_cast<int>(geometry_->rows()) ||
            lane < 0 || lane >= static_cast<int>(kRoadLanes)) {
            return 0;
        }
        switch (geometry_->at(
                    static_cast<std::size_t>(row),
                    static_cast<std::size_t>(lane)).structure) {
        case RoadStructure::HalfBlock:
        case RoadStructure::HalfTunnel:
            return 1;
        case RoadStructure::FullBlock:
        case RoadStructure::FullTunnel:
            return 2;
        default:
            return 0;
        }
    }

    void append_raised_shell(
        const RoadCellGeometry& cell,
        float x0, float x1, float z0, float z1) {
        const int tiers =
            cell.structure == RoadStructure::FullBlock ? 2 : 1;
        const int previous_tiers = raised_tiers(
            static_cast<int>(cell.row) - 1, cell.lane);
        const int left_tiers = raised_tiers(
            cell.row, static_cast<int>(cell.lane) - 1);
        const int right_tiers = raised_tiers(
            cell.row, static_cast<int>(cell.lane) + 1);
        const float height =
            static_cast<float>(tiers) *
            kProductHalfStructureHeight;
        append_quad(
            cell, RoadFaceRole::RaisedRoof,
            {x0, height, z0}, {x1, height, z0},
            {x1, height, z1}, {x0, height, z1});
        for (int tier = 1; tier <= tiers; ++tier) {
            const float y0 =
                static_cast<float>(tier - 1) *
                kProductHalfStructureHeight;
            const float y1 =
                static_cast<float>(tier) *
                kProductHalfStructureHeight;
            if (previous_tiers < tier) {
                append_quad_with_material(
                    cell, RoadFaceRole::RaisedFront,
                    resolved_face_selector(62, false),
                    {x0, y0, z0}, {x0, y1, z0},
                    {x1, y1, z0}, {x1, y0, z0});
            }
            if (left_tiers < tier) {
                append_quad_with_material(
                    cell, RoadFaceRole::RaisedSide,
                    resolved_face_selector(63, true),
                    {x0, y0, z1}, {x0, y1, z1},
                    {x0, y1, z0}, {x0, y0, z0});
            }
            if (right_tiers < tier) {
                append_quad_with_material(
                    cell, RoadFaceRole::RaisedSide,
                    resolved_face_selector(63, false),
                    {x1, y0, z0}, {x1, y1, z0},
                    {x1, y1, z1}, {x1, y0, z1});
            }
        }
    }

    void append_cell(const RoadCellGeometry& cell) {
        const float x0 =
            static_cast<float>(cell.lane) -
            static_cast<float>(kRoadLanes) * 0.5f;
        const float x1 = x0 + 1.0f;
        const float raw_z0 = static_cast<float>(cell.row);
        const float raw_z1 = raw_z0 + 1.0f;
        const float deck_z0 =
            raw_z0 + kProductRoadCellDepthOffset;
        const float deck_z1 =
            raw_z1 + kProductRoadCellDepthOffset;
        const bool entrance = !same_tunnel_family(cell, -1);
        const bool exit = !same_tunnel_family(cell, 1);
        append_deck(
            cell, x0, x1, deck_z0, deck_z1, entrance);
        switch (cell.structure) {
        case RoadStructure::Deck:
            break;
        case RoadStructure::Tube:
            append_exposed_tube(
                cell, x0, x1, raw_z0, raw_z1, entrance);
            break;
        case RoadStructure::HalfBlock:
            append_raised_shell(
                cell, x0, x1,
                raw_z0 + kProductRoadCellDepthOffset,
                raw_z1 + kProductRoadCellDepthOffset);
            break;
        case RoadStructure::HalfTunnel:
            append_carved_tunnel(
                cell, x0, x1, raw_z0, raw_z1,
                kProductHalfStructureHeight, entrance, exit);
            break;
        case RoadStructure::FullBlock:
            append_raised_shell(
                cell, x0, x1,
                raw_z0 + kProductRoadCellDepthOffset,
                raw_z1 + kProductRoadCellDepthOffset);
            break;
        case RoadStructure::FullTunnel:
            append_carved_tunnel(
                cell, x0, x1, raw_z0, raw_z1,
                kProductFullStructureHeight, entrance, exit);
            break;
        }
    }

    std::shared_ptr<const DecodedLevelGeometry> geometry_;
    uint64_t hash_ = UINT64_C(14695981039346656037);
    std::vector<ProductMeshVertex> vertices_;
    std::vector<uint32_t> indices_;
    std::vector<ProductMeshCellRange> ranges_;
    std::array<std::size_t, 6> structure_cells_{};
    std::array<std::size_t, 7> role_faces_{};
};

std::shared_ptr<const ProductSceneMesh> build_product_scene_mesh(
    std::shared_ptr<const DecodedLevelGeometry> geometry) {
    return ProductSceneMeshBuilder(std::move(geometry)).build();
}

} // namespace skyroads
