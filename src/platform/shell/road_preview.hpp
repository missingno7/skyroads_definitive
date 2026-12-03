// The live 3D road view (launcher preview, editor).
#pragma once

#include "pack_pictures.hpp"

namespace shell {

// Live enhanced 3D view of a road in a canvas rectangle: the editor preview
// and the launcher road preview. World picture without the dashboard,
// filled to the frame; widescreen projection through the recovered lens.
// Without a run it is a slow fly-through; with one (set_replay) it plays
// the run back tick by tick, ship included, and loops.
class RoadPreview {
public:
    void set_level(const skyroads::ProductResources& resources,
                   std::size_t playable_level,
                   const skyroads::DecodedRoadLevel& level,
                   std::shared_ptr<const skyroads::GameplayVisualAssets> visuals = nullptr) {
        visuals_ = std::move(visuals);
        const skyroads::GameplayVisualAssets& art = visuals_ ? *visuals_ : resources.visuals();
        geometry_ = skyroads::DecodedLevelGeometry::decode(level, playable_level);
        mesh_ = skyroads::build_product_scene_mesh(geometry_);
        const std::size_t world = playable_level / 3u;
        palette_ = art.palette(level.palette, world);
        builder_ = std::make_unique<skyroads::GameplaySceneBuilder>(
            geometry_, palette_, skyroads::product_gameplay_config(level, true));
        layers_ = std::make_unique<skyroads::ProductEnhancedRasterLayers>();
        layers_->background = art.world_frame(world);
        layers_->background_fill = true;
        rows_ = level.rows.size();
        resources_ = &resources;
        playable_level_ = playable_level;
        level_ = level;
        replay_.reset();
    }

    // Plays `run` instead of the fly-through (it must reproduce on this
    // road: RunLibrary::showcase checks that).
    void set_replay(std::optional<skyroads::RunRecord> run) {
        replay_ = std::move(run);
        stepper_.reset();
    }

    bool ready() const { return mesh_ != nullptr; }
    bool replaying() const { return replay_.has_value(); }
    const std::optional<skyroads::RunRecord>& replay() const { return replay_; }
    std::size_t rows() const { return rows_; }

    // The road seen from a camera row (fractional; the lens is fixed on the
    // road's centre), with an optional overlay: 3D editing.
    void present_view(ProductPlatform& platform, const skyroads::UiCanvas& canvas, skyroads::UiRect r,
                      double row, const skyroads::UiCanvas* overlay) const {
        skyroads::GameplayState state;
        state.position.x = static_cast<std::uint32_t>(std::max(0.0, row) * 65536.0);
        state.position.y = static_cast<std::uint16_t>(
            skyroads::kCrossOrigin * skyroads::kCrossUnit + 3.5 * skyroads::kCrossPerLane * skyroads::kCrossUnit);
        state.position.z = skyroads::kGameplayGround;
        const skyroads::GameplayScene scene = builder_->build(state, skyroads::GameplayPersistent{}, 0);
        present_scenes(platform, canvas, r, mesh_, scene, scene, 1.0, *layers_, overlay);
    }

    // Fly-through: `row` in road rows (fractional), `lane` in 0..7 lanes
    // (3.5 = centre).
    void present(ProductPlatform& platform, const skyroads::UiCanvas& canvas,
                 skyroads::UiRect r, double row, double lane) const {
        skyroads::GameplayState state;
        state.position.x = static_cast<std::uint32_t>(std::max(0.0, row) * 65536.0);
        state.position.y = static_cast<std::uint16_t>(
            skyroads::kCrossOrigin * skyroads::kCrossUnit +
            std::clamp(lane, 0.0, 7.0) * skyroads::kCrossPerLane * skyroads::kCrossUnit);
        state.position.z = skyroads::kGameplayGround;
        const skyroads::GameplayScene scene =
            builder_->build(state, skyroads::GameplayPersistent{}, 0);
        present_scenes(platform, canvas, r, mesh_, scene, scene, 1.0, *layers_);
    }

    // Replay: `seconds` since the preview started. One game tick per
    // 1/36 s as in the game, the last frame held briefly, then it loops.
    void present_replay(ProductPlatform& platform, const skyroads::UiCanvas& canvas,
                        skyroads::UiRect r, double seconds) {
        const std::uint64_t ticks = replay_->ticks.size();
        const std::uint64_t hold = std::uint64_t(1.5 * skyroads::kGameTicksPerSecond);
        const double at = std::max(0.0, seconds) * skyroads::kGameTicksPerSecond;
        const std::uint64_t cycle = std::uint64_t(at) % (ticks + hold);
        if (!stepper_ || cycle < shown_) restart_replay();
        while (shown_ < std::min(cycle, ticks)) {
            const skyroads::RunTick& tick = replay_->ticks[shown_++];
            stepper_->step(skyroads::unpack_controls(tick.controls), tick.clock);
            show_state();
        }
        const double alpha = cycle < ticks ? at - std::floor(at) : 1.0;
        present_scenes(platform, canvas, r, picture_.mesh(), picture_.previous_scene(),
                       picture_.current_scene(), alpha, picture_.layers());
    }

private:
    void restart_replay() {
        const std::size_t world = playable_level_ / 3u;
        picture_.begin_level(playable_level_, world, level_, resources_->trek(),
                             visuals_ ? *visuals_ : resources_->visuals(), palette_);
        stepper_.emplace(level_, replay_->adjust_jumps, replay_->sound_gate());
        shown_ = 0;
        show_state();
    }

    void show_state() {
        const bool sticky = stepper_->persistent().sticky != 0;
        const skyroads::FaithfulFrameResult frame = picture_.render_state(stepper_->state(), sticky);
        picture_.update_enhanced(stepper_->state(), frame, sticky, 0);
        // World and ship only: no dashboard over the preview.
        skyroads::ProductEnhancedRasterLayers& layers = picture_.layers();
        layers.foreground.fill(0);
        layers.cockpit_mask.fill(0);
        layers.wide_cockpit = nullptr;
        layers.background_fill = true;
    }

    void present_scenes(ProductPlatform& platform, const skyroads::UiCanvas& canvas,
                        skyroads::UiRect r,
                        const std::shared_ptr<const skyroads::ProductSceneMesh>& mesh,
                        const skyroads::GameplayScene& previous,
                        const skyroads::GameplayScene& current, double alpha,
                        const skyroads::ProductEnhancedRasterLayers& layers,
                        const skyroads::UiCanvas* overlay = nullptr) const {
        int w = 0;
        int h = 0;
        platform.window_pixel_size(w, h);
        const float sx = float(w) / float(canvas.width());
        const float sy = float(h) / float(canvas.height());
        platform.present_canvas_with_preview(
            canvas.pixels(), canvas.width(), canvas.height(),
            int(r.x * sx), int(h - (r.y + r.h) * sy), int(r.w * sx), int(r.h * sy),
            mesh, previous, current, alpha, layers, overlay, canvas.version());
    }

    std::shared_ptr<const skyroads::DecodedLevelGeometry> geometry_;
    std::shared_ptr<const skyroads::ProductSceneMesh> mesh_;
    std::unique_ptr<skyroads::GameplaySceneBuilder> builder_;
    std::unique_ptr<skyroads::ProductEnhancedRasterLayers> layers_;
    skyroads::GameplayPalette palette_{};
    std::size_t rows_ = 0;
    const skyroads::ProductResources* resources_ = nullptr;
    std::shared_ptr<const skyroads::GameplayVisualAssets> visuals_;
    std::size_t playable_level_ = 0;
    skyroads::DecodedRoadLevel level_{};
    std::optional<skyroads::RunRecord> replay_;
    std::optional<skyroads::GameplayStepper> stepper_;
    skyroads::GameplayPicture picture_;
    std::uint64_t shown_ = 0;  // ticks stepped
};

} // namespace shell
