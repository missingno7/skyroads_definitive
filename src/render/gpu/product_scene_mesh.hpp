// Stable, detached whole-level mesh construction for enhanced presentation.
//
// Gameplay and DecodedLevelGeometry remain authoritative.  This module only
// expands immutable semantic road cells into a camera-independent GPU upload
// payload.  It owns no platform or graphics handles.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#include "gameplay_scene.hpp"

namespace skyroads {

// Enhanced world coordinates are deliberately simple and documented:
//   +X: lane right, one unit per lane
//   +Y: up, deck at zero
//   +Z: forward, one unit per road row
inline constexpr float kProductRoadCellDepthOffset = 0.10f;
// The original draws the road at the position rounded down to an eighth of a
// row (TREKDAT's eight phases, x / 0x2000), so its picture trails the ship's
// true position by 0 to 1/8 row, 1/16 on average. The smooth 3D view stands
// that average behind the true position: as near to the original's picture as
// a continuous view can be (within +-1/16 row), without its stepping.
inline constexpr float kProductOriginalPhaseLag = 1.0f / 16.0f;
// TREKDAT's phase-0 plate-front strip at the camera row covers seven
// logical scanlines.  With the recovered depth-zero scale (46.57 px/lane)
// that is 0.1503 lane units; 0.15 is the continuous source-space value.
inline constexpr float kProductDeckThickness = 0.15f;
inline constexpr float kProductHalfStructureHeight =
    static_cast<float>(0x3200 - 0x2800) /
    static_cast<float>(0x1700);
inline constexpr float kProductFullStructureHeight =
    static_cast<float>(0x3C00 - 0x2800) /
    static_cast<float>(0x1700);
// makeroad.c derives the selector-1 arch from H/W = 20/46.  Its
// smallellips() contracts the vertical interval by 2*ARCHCONST (0.14), not
// by the previously guessed 0.10 lane units.
inline constexpr float kProductTubeOuterHeight = 20.0f / 46.0f;
inline constexpr float kProductTubeInnerHeight =
    kProductTubeOuterHeight * 0.86f;
inline constexpr float kProductTubeInnerHalfWidth = 0.43f;
// The slab tunnels (selectors 3 and 5): makeroad.c cuts archfront1/2 out of
// the block's front with that same smallellips() over the lane and the tube
// height, so the opening is the tube's inner arch, a half-ellipse standing
// upright on the deck. Their entrance cell also paints the Inside element in
// colour 65 (the faithful arch()/double_arch()): that arch carried one cell
// deep. Beyond it the road shows through the opening.
inline constexpr float kProductTunnelOpeningHalfWidth = kProductTubeInnerHalfWidth;
inline constexpr float kProductTunnelOpeningHeight = kProductTubeInnerHeight;

struct ProductMeshVertex {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    uint32_t material = 0;
    uint32_t face_role = 0;
    uint32_t stable_id_low = 0;
    uint32_t stable_id_high = 0;
};

struct ProductMeshCellRange {
    uint64_t stable_id = 0;
    RoadStructure structure = RoadStructure::Deck;
    uint32_t first_index = 0;
    uint32_t index_count = 0;
};

class ProductSceneMesh {
public:
    const std::shared_ptr<const DecodedLevelGeometry>& geometry() const {
        return geometry_;
    }

    uint64_t identity() const {
        return identity_;
    }

    const std::vector<ProductMeshVertex>& vertices() const {
        return vertices_;
    }

    const std::vector<uint32_t>& indices() const {
        return indices_;
    }

    const std::vector<ProductMeshCellRange>& cell_ranges() const {
        return cell_ranges_;
    }

    const std::array<std::size_t, 6>& structure_cells() const {
        return structure_cells_;
    }

    const std::array<std::size_t, 7>& role_faces() const {
        return role_faces_;
    }

private:
    friend class ProductSceneMeshBuilder;
    friend std::shared_ptr<const ProductSceneMesh>
    build_product_scene_mesh(
        std::shared_ptr<const DecodedLevelGeometry> geometry);

    ProductSceneMesh(
        std::shared_ptr<const DecodedLevelGeometry> geometry,
        uint64_t identity,
        std::vector<ProductMeshVertex> vertices,
        std::vector<uint32_t> indices,
        std::vector<ProductMeshCellRange> cell_ranges,
        std::array<std::size_t, 6> structure_cells,
        std::array<std::size_t, 7> role_faces)
        : geometry_(std::move(geometry)),
          identity_(identity),
          vertices_(std::move(vertices)),
          indices_(std::move(indices)),
          cell_ranges_(std::move(cell_ranges)),
          structure_cells_(structure_cells),
          role_faces_(role_faces) {}

    std::shared_ptr<const DecodedLevelGeometry> geometry_;
    uint64_t identity_ = 0;
    std::vector<ProductMeshVertex> vertices_;
    std::vector<uint32_t> indices_;
    std::vector<ProductMeshCellRange> cell_ranges_;
    std::array<std::size_t, 6> structure_cells_{};
    std::array<std::size_t, 7> role_faces_{};
};

// Builds one immutable mesh for the complete level.  Camera motion and
// presentation interpolation are intentionally absent from this interface.
std::shared_ptr<const ProductSceneMesh> build_product_scene_mesh(
    std::shared_ptr<const DecodedLevelGeometry> geometry);

} // namespace skyroads
