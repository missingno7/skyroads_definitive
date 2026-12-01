// Native, caller-driven road run.
//
// RoadRun is the same game as run_gameplay_game_parent/run_gameplay_session
// with ProductHost, expressed as a state machine the shell advances one
// outer frame at a time instead of a blocking loop that calls the host
// back. Every step below mirrors a line of gameplay_session.hpp (itself
// mapped to game.c game_body); skyroads-verify roadrun-check requires
// identical displayed-frame states, control reads, SFX and final session
// state against run_product_level for every road, cadence and DEMO.REC.
//
// Presentation-only parts of game() (opening palette fade, completion
// message, closing fade) are not gameplay and belong to the shell.
// Pausing is the shell not calling frame(): the original pause restores
// the clock to frame_time, which is exactly "no time passed".
#pragma once

#include <cstdint>
#include <vector>

#include "app_product.hpp"
#include "gameplay_session.hpp"
#include "product_flow.hpp"
#include "roads_archive.hpp"
#include "tunnel_profile.hpp"

namespace skyroads {

struct RoadRunConfig {
    bool adjust_jumps = true;  // sky2.c enables mid-air jump correction
    GameplayControlDevice device = GameplayControlDevice::Keyboard;
    ProductFrameCadence cadence = ProductFrameCadence::Original36;
    // forged30 only: PIT divider phase at road start and the number of
    // six-interrupt intervals in the first frame (Forged calibration).
    int timer_phase = 0;
    std::uint32_t initial_intervals = 1;
    bool show_level_only = false;
    GameplaySessionEntryWords entry_words{};
};

// Supplies controls at each read point with the live authoritative state
// (the recorded demo is indexed by the live road position).
class RoadRunControls {
public:
    virtual ~RoadRunControls() = default;
    virtual InputActions read(const GameplayState& live) = 0;
};

enum class RoadRunPhase : std::uint8_t { Racing, RoadEnd, Finished };

struct RoadRunFrame {
    bool displayed = false;        // false when the run ended at this frame's head
    GameplayState state{};         // the frame to draw (display_frame argument)
    bool sticky = false;
    bool road_end = false;         // drawn by the road-end transition
    std::uint32_t clock_ticks = 0; // logical 36 Hz ticks this frame consumed
    std::vector<GameplaySfxEmission> sfx;  // in emission order
};

class RoadRun {
public:
    RoadRun(DecodedRoadLevel level, RoadRunConfig config,
            ProductTickObserver* observer = nullptr);

    // Advances one outer frame. `escape` is the original Esc test at the
    // head of the frame (or of a road-end frame). Returns false once the
    // run has finished; `out` then describes nothing new.
    bool frame(RoadRunControls& controls, bool escape, RoadRunFrame& out);

    RoadRunPhase phase() const { return phase_; }
    bool finished() const { return phase_ == RoadRunPhase::Finished; }
    const GameplaySessionResult& result() const { return result_; }
    const GameplaySession& session() const { return session_; }
    const GameplayConfig& config() const { return config_; }
    const DecodedRoadLevel& level() const { return level_; }
    std::uint64_t displayed_frames() const { return displayed_frames_; }
    std::uint64_t control_reads() const { return control_reads_; }
    // Logical clock ticks scheduled before the current frame's interval
    // (tick-indexed input scripts read their sample at this index).
    std::uint64_t ticks_before_frame() const { return ticks_before_frame_; }

private:
    void racing_frame(RoadRunControls& controls, bool escape, RoadRunFrame& out);
    void road_end_frame(bool escape, RoadRunFrame& out);
    void finish(GameplaySessionResult result);
    InputActions read(RoadRunControls& controls);

    DecodedRoadLevel level_;
    RoadRunConfig run_;
    GameplayConfig config_;
    ProductTickObserver* observer_ = nullptr;
    GameplaySession session_;
    GameplaySessionResult result_{};
    RoadRunPhase phase_ = RoadRunPhase::Racing;
    ProductOuterFrameCadence cadence_{};
    bool first_frame_ = true;
    std::uint16_t now_ = 0;        // the host clock (ProductHost::now_)
    InputActions controls_{};
    std::uint64_t displayed_frames_ = 0;
    std::uint64_t control_reads_ = 0;
    std::uint64_t ticks_total_ = 0;
    std::uint64_t ticks_before_frame_ = 0;
};

} // namespace skyroads
