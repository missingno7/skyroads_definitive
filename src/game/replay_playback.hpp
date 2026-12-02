// Playback of a recorded run for the replay player: a clock in game ticks
// with pause, speed and seeking, re-simulated through GameplayStepper.
// Seeking backwards restarts the simulation; the whole road re-simulates in
// milliseconds, so no snapshots are needed.
//
// Display convention (as in gameplay): the view shows the state after tick
// ceil(position) interpolated from the one before by alpha().
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "replay.hpp"

namespace skyroads {

// How a replay view gets one state (ReplayPlayback::sync).
enum class ReplayFrame : std::uint8_t {
    Shown,    // drawn, as the run drew it
    Skipped,  // passed over by a jump: not drawn, but the view may keep its history
    Whole,    // the first state drawn after a jump: redraw it whole
};

class ReplayPlayback {
public:
    static constexpr std::array<double, 5> kSpeeds{{0.25, 0.5, 1.0, 2.0, 4.0}};
    static constexpr std::size_t kNormalSpeed = 2;
    // Advances larger than this redraw from a fresh view instead of
    // drawing every tick in between.
    static constexpr std::uint32_t kJumpTicks = 8;

    ReplayPlayback(RunRecord run, DecodedRoadLevel level);

    const RunRecord& run() const { return run_; }
    const DecodedRoadLevel& level() const { return level_; }
    std::uint32_t length() const { return std::uint32_t(run_.ticks.size()); }
    double position() const { return position_; }   // ticks, 0..length
    bool at_end() const { return position_ >= double(length()); }

    bool paused() const { return paused_; }
    void set_paused(bool paused);
    void toggle_pause();               // at the end: plays again from the start

    double speed() const { return kSpeeds[speed_]; }
    std::size_t speed_index() const { return speed_; }
    void faster();
    void slower();

    // Real time passes; stops (paused) at the end.
    void advance(double seconds);
    void seek(double position);        // clamped
    void step(int ticks);              // pauses, moves by whole ticks

    // Brings the simulation to the displayed tick. `show(state, sticky,
    // fresh, frame)` gets every state the view has not had yet, in order
    // (state k: after k ticks); `fresh` starts the view over at state 0. A
    // jump of more than kJumpTicks passes the states before the last two
    // over silently (ReplayFrame::Skipped) and draws only the two the view
    // interpolates between, the first of them whole.
    template <class Show>
    void sync(Show&& show) {
        const std::uint32_t target = displayed_tick();
        bool fresh = false;
        if (!stepper_ || target + 1 < next_state_) {
            stepper_.emplace(level_, run_.adjust_jumps, run_.sound_gate());
            next_state_ = 0;
            fresh = true;
        }
        if (next_state_ > target) return;
        const bool jump = target - next_state_ > kJumpTicks;
        while (next_state_ <= target) {
            if (next_state_ > stepper_->ticks()) {
                if (stepper_->finished()) break;
                step_once();
            }
            const ReplayFrame frame = !jump || next_state_ == target ? ReplayFrame::Shown
                : next_state_ + 1 == target ? ReplayFrame::Whole : ReplayFrame::Skipped;
            show(stepper_->state(), sticky(), fresh, frame);
            fresh = false;
            ++next_state_;
        }
        if (jump) sfx_.clear();  // a jump plays none of the ticks it passes
    }

    // The sound effects of the ticks played since the last call, in order.
    // A seek or a jump plays none of the ticks it skips.
    std::vector<GameplaySfxEmission> take_sfx() {
        std::vector<GameplaySfxEmission> out;
        out.swap(sfx_);
        return out;
    }

    double alpha() const;                 // 0..1 between the last two states
    std::uint32_t displayed_tick() const; // ceil(position)

private:
    void step_once();
    bool sticky() const { return stepper_->persistent().sticky != 0; }

    RunRecord run_;
    DecodedRoadLevel level_;
    std::optional<GameplayStepper> stepper_;
    std::uint32_t next_state_ = 0;  // states the view has had (0..ticks+1)
    std::vector<GameplaySfxEmission> sfx_;
    double position_ = 0.0;
    bool paused_ = false;
    std::size_t speed_ = kNormalSpeed;
};

} // namespace skyroads
