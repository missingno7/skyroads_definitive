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
#include "replay_playback.hpp"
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
    // The next render_state redraws the whole playfield (video's all_screen),
    // as the opening ship does, instead of copying only what changed. For a
    // view that starts mid-road, where no opening frame filled the page.
    void redraw_whole_next() { whole_next_ = true; }
    // A frame that is not shown (a replay passing over ticks): only the
    // dashboard advances, keeping the gauge history the shown frames had.
    void advance_dashboard(const GameplayState& state);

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
    bool whole_next_ = false;
    FaithfulHudState hud_for(const GameplayState& state) const;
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
        // The explosion has played out: the original parks frame 0 at height
        // 0, i.e. rows 157..180, wholly under the opaque dashboard (row 138
        // on), so nothing of it is ever seen.
        bool parked = false;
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

// One state of a replay view (ReplayPlayback::sync hands it every state in
// order). `fresh` starts the view over at the run's first state: begin() and
// game()'s opening ship, as the run itself was shown. The faithful presenter
// copies only what changed since the page's last frame, and display_controls()
// paints only the gauges that changed, so a state passed over still advances
// the dashboard, and the first state shown after a jump is redrawn whole.
// `video` has draw_opening_ship, advance_dashboard, redraw_whole_next and
// draw_gameplay_frame (SdlGameplayVideo, or a GameplayPicture adapter).
template <typename Video, typename Begin>
void show_view_state(Video& video, Begin&& begin, const GameplayState& state, bool sticky, bool fresh,
                     ReplayFrame frame) {
    if (fresh) {
        begin();
        const std::uint16_t jump = GameplayPicture::jump_pose(0, kGameplayGround);
        const std::uint16_t turn = GameplayPicture::turn_pose(UINT16_C(0x8000));
        video.draw_opening_ship(gameplay_opening_ship(turn, jump, GameplayVideoMode::VgaLinear));
    }
    switch (frame) {
    case ReplayFrame::Skipped:
        video.advance_dashboard(state);
        return;
    case ReplayFrame::Whole:
        video.redraw_whole_next();
        break;
    case ReplayFrame::Shown:
        break;
    }
    video.draw_gameplay_frame(state, sticky);
}

} // namespace skyroads
