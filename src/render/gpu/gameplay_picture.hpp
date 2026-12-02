// What a gameplay state looks like: the faithful 320x200 frame (playfield,
// ship sprite and dashboard) and the enhanced scene with the native ship
// billboard and shadow. Shared by the gameplay video adapter and by the
// launcher's replay preview, so both draw a state the same way.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "faithful_frame.hpp"
#include "gameplay_game.hpp"
#include "gameplay_scene.hpp"
#include "gles3_renderer.hpp"
#include "product_scene_mesh.hpp"

namespace skyroads {

class GameplayPicture {
public:
    void begin_level(std::size_t playable_level, std::size_t world, const DecodedRoadLevel& level,
                     const TrekArchive& trek, const GameplayVisualAssets& visuals,
                     const GameplayPalette& palette);

    // The original sprite poses.
    static std::uint16_t jump_pose(std::int16_t vertical_velocity, std::uint16_t height);
    static std::uint16_t turn_pose(std::uint16_t cross_road_coordinate);

    // The opening ship over the clean world frame (run_gameplay_game_parent).
    FaithfulFrameResult render_opening(const GameplayOpeningShip& opening);
    // One displayed gameplay state.
    FaithfulFrameResult render_state(const GameplayState& state, bool sticky);

    // Advances the enhanced presentation to a rendered frame: layers, ship
    // and shadow billboards, and the previous/current scene pair.
    void update_enhanced(const GameplayState& state, const FaithfulFrameResult& frame, bool sticky,
                         std::uint16_t visible_page);
    // The ghost to show with the next update_enhanced (null: none).
    void set_ghost(const GameplayState* ghost, bool sticky) {
        ghost_ = ghost;
        ghost_sticky_ = sticky;
    }

    bool has_scenes() const { return previous_scene_.has_value() && current_scene_.has_value(); }
    const GameplayScene& previous_scene() const { return *previous_scene_; }
    const GameplayScene& current_scene() const { return *current_scene_; }
    const ProductEnhancedRasterLayers& layers() const { return *layers_; }
    ProductEnhancedRasterLayers& layers() { return *layers_; }
    const std::shared_ptr<const ProductSceneMesh>& mesh() const { return mesh_; }
    const GameplayConfig& config() const { return config_; }
    const DecodedRoadLevel& level() const { return level_; }
    std::size_t world() const { return world_; }

private:
    bool inside_tunnel(const GameplayState& state) const;
    std::uint16_t surface_height(const GameplayState& state, std::uint16_t cross, bool inside) const;
    std::size_t ship_frame(const GameplayState& state, bool inside, std::uint16_t& screen_height) const;
    // The original sprite placement of a state: its CARS frame and the
    // native (logical) top-left of the sprite at the player's distance.
    struct ShipPlacement {
        std::size_t frame = 0;
        int screen_x = 0;
        std::uint16_t screen_height = 0;
        float x = 0.0f;
        float y = 0.0f;
    };
    ShipPlacement place_ship(const GameplayState& state, bool sticky) const;
    void update_ghost(const GameplayState& player);
    void make_layers(const FaithfulFrameResult& frame, ProductEnhancedRasterLayers& layers) const;

    std::size_t playable_level_ = 0;
    std::size_t world_ = 0;
    DecodedRoadLevel level_{};
    const TrekArchive* trek_ = nullptr;
    const GameplayVisualAssets* visuals_ = nullptr;
    GameplayConfig config_{};
    std::vector<std::uint8_t> road_bytes_;
    FaithfulVgaPresentationState presentation_{};
    std::unique_ptr<ProductEnhancedRasterLayers> layers_;
    std::shared_ptr<const WideCockpit> wide_cockpit_;
    std::uint32_t wide_cockpit_key_ = 0;
    std::shared_ptr<const DecodedLevelGeometry> geometry_;
    std::shared_ptr<const ProductSceneMesh> mesh_;
    std::unique_ptr<GameplaySceneBuilder> scene_builder_;
    std::optional<GameplayScene> previous_scene_;
    std::optional<GameplayScene> current_scene_;
    std::uint64_t scene_tick_ = 0;
    bool has_ship_position_ = false;
    float ship_x_[2] = {0, 0};    // previous, current
    float ship_y_[2] = {0, 0};
    float shadow_x_[2] = {0, 0};
    float shadow_y_[2] = {0, 0};
    const GameplayState* ghost_ = nullptr;
    bool ghost_sticky_ = false;
    bool ghost_was_visible_ = false;
    ProductEnhancedRasterLayers::GhostBillboard ghost_last_{};
};

// Serialised road words, as the faithful video reads them.
std::vector<std::uint8_t> serialize_road(const DecodedRoadLevel& level);

} // namespace skyroads
