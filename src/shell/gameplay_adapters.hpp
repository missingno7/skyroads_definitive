// The game's adapter interfaces (src/runtime/app_product.hpp) on the
// platform: a road's input from the semantic input state or the demo
// recording, its sound effects through the audio output, and its picture
// through the platform's presenter.
#pragma once

#include <cstddef>
#include <cstdint>

#include "app_product.hpp"
#include "gameplay_audio.hpp"
#include "gameplay_picture.hpp"
#include "gameplay_sound.hpp"
#include "gameplay_visual_assets.hpp"

namespace skyroads {
class DemoController;
class GhostRun;
struct Settings;
struct SfxArchive;
}

namespace shell {

class ProductPlatform;
class SdlAudioOutput;

// The state last drawn, for the one-argument read_actions of the demo.
struct GameplayBridgeState {
    skyroads::GameplayState state{};
    bool has_state = false;
};

class SdlGameplayInput final
    : public skyroads::AppInputAdapter {
public:
    SdlGameplayInput(
        ProductPlatform& platform,
        const skyroads::DemoController& demo,
        GameplayBridgeState& bridge);

    // The attract demo: the actions come from DEMO.REC, and a key ends it.
    void set_demo_mode(bool enabled) {
        demo_mode_ = enabled;
    }

    skyroads::InputActions read_actions(
        std::uint64_t simulation_tick,
        const skyroads::GameplayState& live) override;

    skyroads::InputActions read_actions(
        std::uint64_t simulation_tick) override;

    bool escape_requested(
        std::uint64_t displayed_frames) override;

    bool pause_requested() override;

    bool any_key_pressed() override;

private:
    ProductPlatform* platform_;
    const skyroads::DemoController* demo_;
    GameplayBridgeState* bridge_;
    bool demo_mode_ = false;
};

class SdlGameplayAudio final
    : public skyroads::AppAudioAdapter {
public:
    SdlGameplayAudio(
        const skyroads::SfxArchive& archive,
        SdlAudioOutput& output,
        const skyroads::Settings& settings,
        bool sampled_sfx = true);

    bool sound_busy(const skyroads::GameplayState& state,
                    const skyroads::GameplaySfxTape& tick) const override;

    // A road begins: the sound device (the setting; the PC speaker when the
    // distribution has no SFX.SND) and the sound-off option hold for the
    // whole road, and runs record them.
    void begin_level();

    // The gate the road started with (for the run request and its record).
    skyroads::GameplaySoundGate sound_gate() const;

    void advance_by(std::uint32_t logical_ticks) override;

    void emit_sfx(
        const skyroads::GameplaySfxEmission& emission) override;

private:
    // The PC speaker: the setting, or a distribution without SFX.SND.
    bool speaker_now() const;

    skyroads::GameplayAudio gameplay_;
    SdlAudioOutput* output_;
    const skyroads::Settings* settings_;
    bool sampled_sfx_ = true;
    skyroads::GameplaySoundGate gate_;
};

class SdlGameplayVideo final
    : public skyroads::AppVideoAdapter {
public:
    SdlGameplayVideo(
        ProductPlatform& platform,
        GameplayBridgeState& bridge);

    void begin_level(
        std::size_t playable_level,
        std::size_t archive_index,
        std::size_t world,
        const skyroads::DecodedRoadLevel& level,
        const skyroads::TrekArchive& trek,
        const skyroads::GameplayVisualAssets& visuals,
        const skyroads::IndexedFrame& bootstrap,
        const skyroads::GameplayPalette& palette) override;

    void begin_game_scratch() override;

    void reset_dashboard(
        const skyroads::GameplayDashboardReset& reset) override;

    void reset_page() override;

    void restore_background(
        const skyroads::GameplayBackgroundRestore& restore) override;

    void draw_gravity_indicator(
        const skyroads::GameplayGravityIndicator& indicator) override;

    uint16_t select_jump_pose(
        int16_t vertical_velocity,
        uint16_t height) override;

    uint16_t select_turn_pose(
        uint16_t cross_road_coordinate) override;

    void draw_opening_ship(
        const skyroads::GameplayOpeningShip& opening) override;

    void palette_transition(
        skyroads::GameplayPaletteTransition transition,
        uint16_t ticks) override;

    // See GameplayPicture::redraw_whole_next.
    void redraw_whole_next() { picture_.redraw_whole_next(); }
    void advance_dashboard(const skyroads::GameplayState& state) { picture_.advance_dashboard(state); }

    // The ghost drawn with the following frames (null: none). Shown while
    // its run lasts, in the 3D view.
    void set_ghost(const skyroads::GhostRun* ghost) { ghost_ = ghost; }

    void draw_gameplay_frame(
        const skyroads::GameplayState& state,
        bool sticky) override;

    void draw_gameplay_controls(
        const skyroads::GameplayState& state) override;

    void begin_road_end() override;

    void switch_pages(uint16_t visible_page) override;

    void initialize_completion_screen() override;

    void draw_completion_message(
        const skyroads::GameplayCompletionDisplay& display,
        const char* text) override;

    void delay_ticks(uint16_t ticks) override;

    void end_level();

    // Presents the last drawn state, interpolated by alpha (replay player).
    bool present_frame(double alpha) { return present(alpha); }

    // The Android menu button over a road (not over a replay, whose own bar
    // has the controls).
    void set_menu_button(bool shown) { menu_button_ = shown; }

private:
    void update_enhanced_presentation(
        const skyroads::GameplayState& state,
        const skyroads::FaithfulFrameResult& result,
        bool sticky);
    static void add_android_menu_button(skyroads::ProductEnhancedRasterLayers& layers);
    bool present(double alpha);

    ProductPlatform* platform_;
    GameplayBridgeState* bridge_;
    std::size_t world_ = 0;
    const skyroads::GameplayVisualAssets* visuals_ = nullptr;
    skyroads::IndexedFrame frame_{};
    skyroads::GameplayPalette palette_{};
    skyroads::GameplayPalette game_palette_{};
    skyroads::GameplayPicture picture_;
    bool road_end_active_ = false;
    const skyroads::GhostRun* ghost_ = nullptr;
    uint16_t visible_page_ = 0;
    bool menu_button_ = true;
};

} // namespace shell
