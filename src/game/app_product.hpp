// The game's application boundary: resources, and the adapters a road is
// driven through.
//
// It sits over the gameplay, level, TREK and indexed-picture models.
// Presentation, input and audio are adapters: the SDL shell supplies the
// faithful and GPU ones, app_headless.cpp a headless one, and the verifier
// recording ones. All of them see the same immutable state.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>

#include "gameplay_game.hpp"
#include "gameplay_sound.hpp"
#include "product_flow.hpp"
#include "gameplay_visual_assets.hpp"
#include "product_asset_reader.hpp"
#include "roads_archive.hpp"
#include "trek_archive.hpp"
#include "tunnel_profile.hpp"

namespace skyroads {

class ProductResources {
public:
    static ProductResources load(
        const std::filesystem::path& asset_directory);
    static ProductResources load(ProductAssetReader& assets);

    const RoadsArchive& roads() const {
        return roads_;
    }

    const TrekArchive& trek() const {
        return trek_;
    }

    const GameplayVisualAssets& visuals() const {
        return visuals_;
    }

private:
    ProductResources(
        RoadsArchive roads,
        TrekArchive trek,
        GameplayVisualAssets visuals)
        : roads_(std::move(roads)),
          trek_(std::move(trek)),
          visuals_(std::move(visuals)) {}

    RoadsArchive roads_;
    TrekArchive trek_;
    GameplayVisualAssets visuals_;
};

// Observes every fixed physics step of a product run: the controls the
// session applied, the game clock the step saw, and its result. Used for
// ghost recording/playback; observers never feed back into the simulation.
class ProductTickObserver {
public:
    virtual ~ProductTickObserver() = default;
    virtual void on_tick(const InputActions& controls, std::uint16_t clock,
                         const GameplayTickResult& result) = 0;
};

// Several observers of one run (the recorder, a ghost, a tick counter), in
// order.
class ProductTickObservers final : public ProductTickObserver {
public:
    void add(ProductTickObserver* observer) {
        if (observer != nullptr) observers_.push_back(observer);
    }
    void on_tick(const InputActions& controls, std::uint16_t clock,
                 const GameplayTickResult& result) override {
        for (ProductTickObserver* observer : observers_) observer->on_tick(controls, clock, result);
    }

private:
    std::vector<ProductTickObserver*> observers_;
};

// Input owns semantic actions only.  Device key codes and event APIs belong
// in concrete platform adapters.
class AppInputAdapter {
public:
    virtual ~AppInputAdapter() = default;

    virtual InputActions read_actions(
        std::uint64_t simulation_tick) = 0;

    // Same, with the authoritative state at the sampling point. The
    // recorded demo is indexed by the live road position (game.c samples
    // it once per tick), so adapters replaying DEMO.REC must use this
    // rather than the last displayed state.
    virtual InputActions read_actions(
        std::uint64_t simulation_tick, const GameplayState& live) {
        (void)live;
        return read_actions(simulation_tick);
    }

    virtual bool escape_requested(
        std::uint64_t displayed_frames) {
        (void)displayed_frames;
        return false;
    }

    virtual bool pause_requested() {
        return false;
    }

    virtual bool any_key_pressed() {
        return false;
    }

    virtual void center_pointer(uint16_t x, uint16_t y) {
        (void)x;
        (void)y;
    }
};

// Indexed presentation owns the complete frame lifecycle.  Level resources
// passed to begin_level() remain valid until the road ends (end_level), but
// are immutable and product-owned.  They give a faithful adapter the decoded
// road, projection shapes, sprites/HUD, bootstrap frame, and palette without
// exposing a file format or machine address.  draw_gameplay_frame receives the
// sole authoritative native GameplayState; adapters must not mutate it or
// maintain a second simulation.
class AppVideoAdapter {
public:
    virtual ~AppVideoAdapter() = default;

    virtual void begin_level(
        std::size_t playable_level,
        std::size_t archive_index,
        std::size_t world,
        const DecodedRoadLevel& level,
        const TrekArchive& trek,
        const GameplayVisualAssets& visuals,
        const IndexedFrame& bootstrap,
        const GameplayPalette& palette) = 0;

    virtual void begin_game_scratch() = 0;
    virtual void reset_dashboard(
        const GameplayDashboardReset& reset) = 0;
    virtual void reset_page() = 0;
    virtual void restore_background(
        const GameplayBackgroundRestore& restore) = 0;
    virtual void draw_gravity_indicator(
        const GameplayGravityIndicator& indicator) = 0;

    virtual uint16_t select_jump_pose(
        int16_t vertical_velocity, uint16_t height) = 0;
    virtual uint16_t select_turn_pose(
        uint16_t cross_road_coordinate) = 0;
    virtual void draw_opening_ship(
        const GameplayOpeningShip& opening) = 0;

    virtual void palette_transition(
        GameplayPaletteTransition transition,
        uint16_t ticks) = 0;
    virtual void draw_gameplay_frame(
        const GameplayState& state, bool sticky) = 0;
    virtual void draw_gameplay_controls(
        const GameplayState& state) = 0;
    virtual void begin_road_end() {}
    virtual void switch_pages(uint16_t visible_page) = 0;

    virtual void initialize_completion_screen() = 0;
    virtual void draw_completion_message(
        const GameplayCompletionDisplay& display,
        const char* text) = 0;
    virtual void delay_ticks(uint16_t ticks) = 0;
};

// Audio receives ordered semantic SFX events.  It may answer whether a sound
// is still active, but it cannot alter gameplay state.
class AppAudioAdapter {
public:
    virtual ~AppAudioAdapter() = default;

    // sound_fx_playing() at the bounce test: `tick` holds the effects the
    // tick has already started (GameplaySoundGate).
    virtual bool sound_busy(
        const GameplayState& state, const GameplaySfxTape& tick) const = 0;
    virtual void emit_sfx(
        const GameplaySfxEmission& emission) = 0;
    // Advances product-owned canonical sampled audio. Host callbacks only
    // consume the resulting frames and never advance gameplay audio state.
    virtual void advance_by(uint32_t logical_ticks) {
        (void)logical_ticks;
    }
};

struct ProductRunRequest {
    // Zero-based playable selector.  ROADS.LZS archive entry zero is the
    // attract road, so playable selector N resolves to archive entry N + 1.
    std::size_t playable_level = 0;
    // Attract mode selects archive road zero/world zero while retaining the
    // same gameplay/session authority.  playable_level is ignored.
    bool attract = false;
    std::uint64_t maximum_displayed_frames = 600;
    GameplayControlDevice control_device =
        GameplayControlDevice::Keyboard;
    bool adjust_jumps = false;
    GameplaySessionEntryWords entry_words{};
    // The sound device and sound-off option: when a bounce starts its sound.
    GameplaySoundGate sound{};
    // DEMO_VERSION show_level_only preview (German shareware demo).
    bool show_level_only = false;
    // Optional per-tick observer (ghost recording/playback).
    ProductTickObserver* tick_observer = nullptr;
    // A road given directly (a pack map) instead of an archive entry
    // (ProductRoadDriver only). It is drawn with the art of `world`;
    // playable_level then only tags the scene (0..29) and `final_road`
    // chooses the completion message.
    std::shared_ptr<const DecodedRoadLevel> road;
    std::size_t world = 0;
    bool final_road = false;
    // Art to draw with instead of the resources' own (ProductRoadDriver
    // only): the base game's art with the map's background in `world`.
    std::shared_ptr<const GameplayVisualAssets> visuals;
};

struct ProductRunResult {
    GameplayGameOutcome game{};
    std::size_t archive_index = 0;
    std::size_t world = 0;
    std::uint64_t displayed_frames = 0;
    std::uint64_t simulation_ticks = 0;
    std::uint64_t emitted_sfx = 0;
};

std::size_t product_world_for_level(
    std::size_t playable_level);

GameplayConfig product_gameplay_config(
    const DecodedRoadLevel& level,
    bool adjust_jumps);

uint16_t product_road_word(
    const DecodedRoadLevel& level,
    const RoadCellResult& cell);

class RoadRun;

// One road driven frame by frame by its caller (the shell): the game()
// prologue, then one outer frame per frame() call through the native
// RoadRun, then the game() epilogue. Between frames the caller owns the
// time: it may pause, show menus or abort. Adapter calls are made in
// exactly the order ProductHost makes them, so presentation and audio
// match run_product_level (skyroads-verify roadrun-check).
class ProductRoadDriver {
public:
    ProductRoadDriver(const ProductResources& resources,
                      const ProductRunRequest& request,
                      AppInputAdapter& input,
                      AppVideoAdapter& video,
                      AppAudioAdapter& audio);
    ~ProductRoadDriver();
    ProductRoadDriver(const ProductRoadDriver&) = delete;
    ProductRoadDriver& operator=(const ProductRoadDriver&) = delete;

    void open();               // dashboard, opening ship, palette fade-in
    bool frame(bool escape);   // false once the run has ended
    void abort();              // end the run as an abort
    void close();              // completion message, palette fade-out

    const RoadRun& run() const;
    ProductRunResult result() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The whole road in one call through the session transliteration of game.c
// (ProductHost). Nothing ships on it any more: the shell and the headless
// runner use ProductRoadDriver. It stays as the reference the verifier
// compares the driver with (roadrun-check, cross-check).
ProductRunResult run_product_level(
    const ProductResources& resources,
    const ProductRunRequest& request,
    AppInputAdapter& input,
    AppVideoAdapter& video,
    AppAudioAdapter& audio);

} // namespace skyroads
