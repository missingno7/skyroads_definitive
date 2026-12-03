#include "road_run.hpp"

#include "tunnel_profile.hpp"

namespace skyroads {

RoadRun::RoadRun(DecodedRoadLevel level, RoadRunConfig config, ProductTickObserver* observer)
    : level_(std::move(level)),
      run_(config),
      config_(product_gameplay_config(level_, config.adjust_jumps)),
      observer_(observer),
      session_(initialize_gameplay_session(config_, config.entry_words)) {
    // run_gameplay_game: show_level_only and its timer are set on entry.
    session_.show_level_only = run_.show_level_only;
    session_.show_level_timer = 0;
    session_.physics_ticks = 0;
}

void RoadRun::finish(GameplaySessionResult result) {
    result_ = result;
    phase_ = RoadRunPhase::Finished;
}

InputActions RoadRun::read(RoadRunControls& controls) {
    return controls.read(session_.gameplay);
}

bool RoadRun::frame(RoadRunControls& controls, bool escape, RoadRunFrame& out) {
    if (phase_ == RoadRunPhase::Finished) {
        out = RoadRunFrame{};
        return false;
    }
    if (begin_frame(escape, out)) end_frame(controls, out);
    return true;
}

bool RoadRun::begin_frame(bool escape, RoadRunFrame& out) {
    out = RoadRunFrame{};
    if (phase_ == RoadRunPhase::Finished) return false;
    ending_road_end_ = phase_ == RoadRunPhase::RoadEnd;
    if (phase_ == RoadRunPhase::Racing) {
        racing_begin(escape, out);
    } else {
        road_end_begin(escape, out);
    }
    awaiting_end_ = out.displayed;
    return out.displayed;
}

void RoadRun::end_frame(RoadRunControls& controls, RoadRunFrame& out) {
    if (!awaiting_end_) return;
    awaiting_end_ = false;
    if (ending_road_end_) {
        road_end_end(out);
    } else {
        racing_end(controls, out);
    }
}

void RoadRun::abort() {
    if (phase_ != RoadRunPhase::Finished) finish(gameplay_abort_result());
    awaiting_end_ = false;
}

// One iteration of run_gameplay_session's outer loop, up to the point where
// the frame is shown and the clock has moved on (display_frame,
// display_controls, update_gameplay_warning, wait, switch_pages).
void RoadRun::racing_begin(bool escape, RoadRunFrame& out) {
    GameplaySession& s = session_;
    // synchronize_clock; wrap handling.
    s.gameplay.clock = now_;
    if (s.gameplay.clock < s.computed_time) {
        s.computed_time = 0;
        now_ = 0;
        s.gameplay.clock = 0;
    }
    s.frame_time = s.gameplay.clock;

    if (escape) {
        finish(gameplay_abort_result());
        return;
    }
    if (gameplay_session_terminal(s.gameplay)) {
        finish(gameplay_crash_result(s.gameplay.crash));
        return;
    }

    // display_frame
    out.displayed = true;
    out.state = s.gameplay;
    out.sticky = s.persistent.sticky != 0;
    ++displayed_frames_;

    // display_controls, then wait until Time changes: one tick.
    ticks_before_frame_ = ticks_total_;
    ticks_total_ += 1;
    now_ = static_cast<std::uint16_t>(now_ + 1u);
    out.clock_ticks += 1;

    // synchronize_clock; update_gameplay_warning.
    s.gameplay.clock = now_;
    {
        const std::uint16_t blink = gameplay_warning_blink_on(s.gameplay.clock) ? 1 : 0;
        const bool resource_out =
            s.gameplay.crash == CrashType::OxygenOut || s.gameplay.crash == CrashType::FuelOut;
        if (resource_out && blink != s.previous_warning_blink && blink != 0) {
            const GameplaySfxEmission warning{
                SfxEvent::FuelOut, s.gameplay.clock, s.gameplay.position,
                s.gameplay.forward_velocity, s.gameplay.fuel, s.gameplay.oxygen,
                s.gameplay.crash, s.gameplay.burning_time,
            };
            s.gameplay.sound_started_at = s.gameplay.clock;
            run_.sound.emitted(warning.event, warning.clock);
            out.sfx.push_back(warning);
        }
        s.previous_warning_blink = blink;
    }
    // wait_while_clock_equals(frame_time) is satisfied by that tick.

}

// The rest of the iteration: read the controls and run the elapsed ticks.
void RoadRun::racing_end(RoadRunControls& controls, RoadRunFrame& out) {
    GameplaySession& s = session_;
    if (run_.device != GameplayControlDevice::Demo) {
        controls_ = read(controls);
        if (s.show_level_only) controls_ = InputActions{};
    }

    const auto road_word = [&](const RoadCellResult& cell) { return product_road_word(level_, cell); };
    const auto max_h = [](std::uint16_t seg) { return kTargetTunnelProfile.maximum(seg); };
    const auto min_h = [](std::uint16_t seg) { return kTargetTunnelProfile.minimum(seg); };
    for (;;) {
        s.gameplay.clock = now_;
        if (!(s.computed_time < s.gameplay.clock)) break;
        if (run_.device == GameplayControlDevice::Demo) controls_ = read(controls);

        // apply_show_level_only
        if (s.show_level_only && s.show_level_timer++ >= kShowLevelTime &&
            s.gameplay.crash == CrashType::None && s.gameplay.burning_time == 0) {
            s.gameplay.crash = CrashType::Explosion;
            s.gameplay.burning_time = 1;
            GameplaySfxEmission e;
            e.event = SfxEvent::Explosion;
            e.clock = s.gameplay.clock;
            e.position = s.gameplay.position;
            e.forward_velocity = s.gameplay.forward_velocity;
            e.fuel = s.gameplay.fuel;
            e.oxygen = s.gameplay.oxygen;
            e.crash = s.gameplay.crash;
            e.burning_time = s.gameplay.burning_time;
            run_.sound.emitted(e.event, e.clock);
            out.sfx.push_back(e);
        }

        const std::uint16_t tick_clock = s.gameplay.clock;
        const GameplayTickResult tick = gameplay_tick(
            s.gameplay, s.persistent, config_, controls_, road_word, max_h, min_h,
            [&](const GameplayState& state, const GameplaySfxTape& t) { return run_.sound.busy(state, t); });
        s.gameplay = tick.state;
        ++s.physics_ticks;
        s.persistent = tick.persistent;
        run_.sound.after_tick(tick.sfx);
        for (std::size_t i = 0; i < tick.sfx.count; ++i) out.sfx.push_back(tick.sfx.events[i]);
        if (observer_ != nullptr) observer_->on_tick(controls_, tick_clock, tick);

        if (tick.exit == GameplayTickExit::RoadEnd) {
            // run_gameplay_road_end prologue: z = 0; Time = 0.
            s.gameplay.position.z = 0;
            s.gameplay.clock = 0;
            now_ = 0;
            phase_ = RoadRunPhase::RoadEnd;
            return;
        }
        s.computed_time = static_cast<std::uint16_t>(s.computed_time + 1u);
    }
}

// One iteration of run_gameplay_road_end: the check and display_frame ...
void RoadRun::road_end_begin(bool escape, RoadRunFrame& out) {
    GameplaySession& s = session_;
    s.gameplay.clock = now_;
    if (s.gameplay.clock >= kGameplayRoadEndTime) {
        finish(gameplay_complete_result());
        return;
    }
    if (escape) {
        finish(gameplay_abort_result());
        return;
    }
    out.displayed = true;
    out.road_end = true;
    out.state = s.gameplay;
    out.sticky = false;
    ++displayed_frames_;
}

// ... then wait for one timer change (one tick) and move on.
void RoadRun::road_end_end(RoadRunFrame& out) {
    GameplaySession& s = session_;
    // Wait for one timer change: one tick.
    now_ = static_cast<std::uint16_t>(now_ + 1u);
    out.clock_ticks += 1;
    ticks_before_frame_ = ticks_total_;
    ticks_total_ += 1;
    s.gameplay.clock = now_;
    s.gameplay.position.x += gameplay_detail::bits_from_i32(s.gameplay.forward_velocity);
}

} // namespace skyroads
