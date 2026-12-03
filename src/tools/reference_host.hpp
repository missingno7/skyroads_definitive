// Reference hosts for the session transliteration of game.c
// (gameplay_session.hpp, gameplay_game.hpp).
//
// Nothing here ships. The game runs on RoadRun (src/runtime/road_run.hpp),
// a state machine written separately from the session loop. The verifier
// runs whole roads through the session with these hosts and requires
// RoadRun, the replay stepper and the original game's own traces to agree
// with them (skyroads-verify roadrun-check, ghost-check, oracle, frames).
#pragma once

#include <cstdint>
#include <stdexcept>

#include "app_product.hpp"
#include "gameplay_game.hpp"
#include "tunnel_profile.hpp"

namespace skyroads {

// What every reference host does the same way: the game clock (one tick
// per displayed frame, the road end's wait for a timer edge), the video
// pages, the frame and effect counts, and the calls into the video and
// audio adapters in game.c's order. A host adds where its controls come
// from and what it observes.
class SessionHostBase {
public:
    SessionHostBase(AppVideoAdapter& video, AppAudioAdapter& audio, GameplaySoundGate gate)
        : video_(video), audio_(audio), gate_(gate) {}

    void begin_game_scratch() { video_.begin_game_scratch(); }
    void install_game_input() {}
    void uninstall_game_input() {}
    void reset_gameplay_dashboard(const GameplayDashboardReset& reset) { video_.reset_dashboard(reset); }
    void reset_gameplay_video_page() {
        page_ = 0;
        video_.reset_page();
    }
    void restore_game_background(const GameplayBackgroundRestore& restore) { video_.restore_background(restore); }
    void draw_gravity_indicator(const GameplayGravityIndicator& indicator) {
        video_.draw_gravity_indicator(indicator);
    }
    uint16_t select_jump_pose(int16_t vertical_velocity, uint16_t height) {
        return video_.select_jump_pose(vertical_velocity, height);
    }
    uint16_t select_turn_pose(uint16_t cross_road_coordinate) {
        return video_.select_turn_pose(cross_road_coordinate);
    }
    void draw_opening_ship(const GameplayOpeningShip& opening) { video_.draw_opening_ship(opening); }
    void fade_game_palette(GameplayPaletteTransition transition, uint16_t ticks) {
        video_.palette_transition(transition, ticks);
    }
    uint16_t current_gameplay_video_page() const { return page_; }
    void set_gameplay_video_page(uint16_t page) { page_ = page; }
    void switch_pages() {
        page_ = static_cast<uint16_t>(page_ == 0 ? 1 : 0);
        video_.switch_pages(page_);
    }
    void initialize_completion_screen() { video_.initialize_completion_screen(); }
    void draw_completion_message(const GameplayCompletionDisplay& display) {
        video_.draw_completion_message(display, gameplay_completion_text(display.message));
    }
    void delay_ticks(uint16_t ticks) {
        now_ = static_cast<uint16_t>(now_ + ticks);
        audio_.advance_by(ticks);
        video_.delay_ticks(ticks);
    }

    uint16_t clock() {
        if (road_end_clock_reads_before_increment_ >= 0) {
            if (road_end_clock_reads_before_increment_ == 0) {
                // run_gameplay_road_end waits for one timer change.
                now_ = static_cast<uint16_t>(now_ + 1u);
                audio_.advance_by(1);
                road_end_clock_reads_before_increment_ = -1;
            } else {
                --road_end_clock_reads_before_increment_;
            }
        }
        return now_;
    }

    void set_clock(uint16_t value) {
        // run_gameplay_road_end resets the clock after at least one normal
        // frame.  This distinguishes its wait cadence from initial time zero.
        if (value == 0 && displayed_frames_ != 0) {
            road_end_mode_ = true;
            video_.begin_road_end();
        }
        now_ = value;
    }

    void display_frame(const GameplayState& state, bool sticky) {
        video_.draw_gameplay_frame(state, sticky);
        ++displayed_frames_;
        if (road_end_mode_) {
            // display_road_end captures one unchanged clock value and then
            // waits for the next deterministic 36 Hz edge.
            road_end_clock_reads_before_increment_ = 1;
        }
    }

    void display_controls(const GameplayState& state) {
        video_.draw_gameplay_controls(state);
        // game.c: after drawing, wait until Time changes. On hardware that
        // renders within one tick that is exactly one 36 Hz tick.
        now_ = static_cast<uint16_t>(now_ + 1u);
        audio_.advance_by(1);
    }

    // sound_fx_playing() at the bounce test: `tick` holds the effects the
    // tick has already started.
    bool sound_busy(const GameplayState& state, const GameplaySfxTape& tick) {
        return gate_.busy(state, tick);
    }

    void emit_sfx(const GameplaySfxEmission& emission) {
        gate_.emitted(emission.event, emission.clock);
        audio_.emit_sfx(emission);
        ++emitted_sfx_;
    }

    std::uint64_t displayed_frames() const { return displayed_frames_; }
    std::uint64_t emitted_sfx() const { return emitted_sfx_; }

protected:
    AppVideoAdapter& video_;
    AppAudioAdapter& audio_;
    GameplaySoundGate gate_;  // the sound device and the sound-off option of this run
    uint16_t now_ = 0;
    uint16_t page_ = 0;
    bool road_end_mode_ = false;
    int road_end_clock_reads_before_increment_ = -1;
    std::uint64_t displayed_frames_ = 0;
    std::uint64_t emitted_sfx_ = 0;
};

// The reference host over the adapter interfaces the game itself uses:
// controls and escape come from an AppInputAdapter, and each physics step
// goes to the request's tick observer. Pause and "any key" are never
// pressed: the game pauses by not advancing a road, outside the session.
class ProductHost : public SessionHostBase {
public:
    ProductHost(const ProductRunRequest& request, AppInputAdapter& input, AppVideoAdapter& video,
                AppAudioAdapter& audio)
        : SessionHostBase(video, audio, request.sound), request_(request), input_(input) {}

    void center_mouse(uint16_t, uint16_t) {}
    bool pause_key() { return false; }
    bool any_key() { return false; }
    bool escape_key() {
        return displayed_frames_ >= request_.maximum_displayed_frames ||
               input_.escape_requested(displayed_frames_);
    }

    InputActions read_controls(const GameplayState& live) {
        const InputActions actions = input_.read_actions(simulation_ticks_, live);
        ++simulation_ticks_;
        return actions;
    }

    void observe_tick(const InputActions& controls, uint16_t clock, const GameplayTickResult& result) {
        if (request_.tick_observer != nullptr) request_.tick_observer->on_tick(controls, clock, result);
    }

    std::uint64_t simulation_ticks() const { return simulation_ticks_; }

private:
    const ProductRunRequest& request_;
    AppInputAdapter& input_;
    std::uint64_t simulation_ticks_ = 0;
};

// One road of ROADS.LZS as game() gets it: decoded, with its config and
// game request, and announced to the video adapter (begin_level).
struct ReferenceRoad {
    std::size_t archive_index = 0;
    std::size_t world = 0;
    DecodedRoadLevel level;
    GameplayConfig config{};
    GameplayGameRequest game;

    uint16_t road_word(const RoadCellResult& cell) const { return product_road_word(level, cell); }
    static uint16_t max_tunnel_height(uint16_t segment) { return kTargetTunnelProfile.maximum(segment); }
    static uint16_t min_tunnel_height(uint16_t segment) { return kTargetTunnelProfile.minimum(segment); }
};

inline ReferenceRoad open_reference_road(const ProductResources& resources, bool attract,
                                         std::size_t playable_level, bool adjust_jumps,
                                         GameplayControlDevice control_device, AppVideoAdapter& video) {
    ReferenceRoad road;
    road.archive_index = attract ? 0u : road_archive_index_for_playable(playable_level);
    road.world = attract ? 0u : product_world_for_level(playable_level);
    road.level = resources.roads().decode(road.archive_index);
    road.config = product_gameplay_config(road.level, adjust_jumps);
    video.begin_level(attract ? 0u : playable_level, road.archive_index, road.world, road.level,
                      resources.trek(), resources.visuals(), resources.visuals().base_frame(road.world),
                      resources.visuals().palette(road.level.palette, road.world));
    road.game.final_road = !attract && playable_level + 1u == kPlayableLevelCount;
    road.game.video_mode = GameplayVideoMode::VgaLinear;
    road.game.control_device = control_device;
    return road;
}

// The whole road in one call through the session, with a ProductHost.
inline ProductRunResult run_product_level(const ProductResources& resources, const ProductRunRequest& request,
                                          AppInputAdapter& input, AppVideoAdapter& video,
                                          AppAudioAdapter& audio) {
    if (resources.roads().level_count() != kPlayableLevelCount + 1u) {
        throw std::runtime_error("ROADS.LZS does not contain one attract road and thirty playable roads");
    }
    ReferenceRoad road = open_reference_road(resources, request.attract, request.playable_level,
                                             request.adjust_jumps, request.control_device, video);
    road.game.entry_words = request.entry_words;
    road.game.show_level_only = request.show_level_only;

    ProductHost host(request, input, video, audio);
    ProductRunResult result;
    result.archive_index = road.archive_index;
    result.world = road.world;
    result.game = run_gameplay_game(
        road.game, road.config, host, [&](const RoadCellResult& cell) { return road.road_word(cell); },
        &ReferenceRoad::max_tunnel_height, &ReferenceRoad::min_tunnel_height);
    result.displayed_frames = host.displayed_frames();
    result.simulation_ticks = host.simulation_ticks();
    result.emitted_sfx = host.emitted_sfx();
    return result;
}

} // namespace skyroads
