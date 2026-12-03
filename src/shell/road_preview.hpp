// The live 3D road view (launcher preview, editor).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

#include "gameplay_picture.hpp"
#include "gameplay_scene.hpp"
#include "gameplay_visual_assets.hpp"
#include "gles3_renderer.hpp"
#include "product_scene_mesh.hpp"
#include "replay.hpp"
#include "roads_archive.hpp"
#include "ui_canvas.hpp"

namespace skyroads {
class ProductResources;
}

namespace shell {

class ProductPlatform;

// Live enhanced 3D view of a road in a canvas rectangle: the editor preview
// and the launcher road preview. World picture without the dashboard,
// filled to the frame; widescreen projection through the recovered lens.
// Without a run it is a slow fly-through; with one (set_replay) it plays
// the run back tick by tick, ship included, and loops.
class RoadPreview {
public:
    // `resources` is referred to until the next set_level.
    void set_level(const skyroads::ProductResources& resources,
                   std::size_t playable_level,
                   const skyroads::DecodedRoadLevel& level,
                   std::shared_ptr<const skyroads::GameplayVisualAssets> visuals = nullptr);

    // Plays `run` instead of the fly-through (it must reproduce on this
    // road: RunLibrary::showcase checks that).
    void set_replay(std::optional<skyroads::RunRecord> run);

    bool ready() const { return mesh_ != nullptr; }
    bool replaying() const { return replay_.has_value(); }
    std::size_t rows() const { return rows_; }

    // The road seen from a camera row (fractional; the lens is fixed on the
    // road's centre), with an optional overlay: 3D editing.
    void present_view(ProductPlatform& platform, const skyroads::UiCanvas& canvas, skyroads::UiRect r,
                      double row, const skyroads::UiCanvas* overlay) const;

    // Fly-through: `row` in road rows (fractional), `lane` in 0..7 lanes
    // (3.5 = centre).
    void present(ProductPlatform& platform, const skyroads::UiCanvas& canvas,
                 skyroads::UiRect r, double row, double lane) const;

    // Replay: `seconds` since the preview started. One game tick per
    // 1/36 s as in the game, the last frame held briefly, then it loops.
    void present_replay(ProductPlatform& platform, const skyroads::UiCanvas& canvas,
                        skyroads::UiRect r, double seconds);

private:
    void restart_replay();
    void show_state();
    void present_scenes(ProductPlatform& platform, const skyroads::UiCanvas& canvas,
                        skyroads::UiRect r,
                        const std::shared_ptr<const skyroads::ProductSceneMesh>& mesh,
                        const skyroads::GameplayScene& previous,
                        const skyroads::GameplayScene& current, double alpha,
                        const skyroads::ProductEnhancedRasterLayers& layers,
                        const skyroads::UiCanvas* overlay = nullptr) const;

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
