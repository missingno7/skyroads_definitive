#include "road_run.hpp"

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
    cadence_.set_mode(run_.cadence);
}

void RoadRun::finish(GameplaySessionResult result) {
    result_ = result;
    phase_ = RoadRunPhase::Finished;
}

InputActions RoadRun::read(RoadRunControls& controls) {
    ++control_reads_;
    return controls.read(session_.gameplay);
}

bool RoadRun::frame(RoadRunControls& controls, bool escape, RoadRunFrame& out) {
    out = RoadRunFrame{};
    if (phase_ == RoadRunPhase::Finished) return false;
    if (phase_ == RoadRunPhase::Racing) {
        racing_frame(controls, escape, out);
    } else {
        road_end_frame(escape, out);
    }
    return true;
}

// One iteration of run_gameplay_session's outer loop.
void RoadRun::racing_frame(RoadRunControls& controls, bool escape, RoadRunFrame& out) {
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

    // display_controls: the host advances its clock by the ticks of the
    // captured outer interval(s).
    std::uint32_t intervals = 1;
    if (first_frame_) {
        if (run_.cadence == ProductFrameCadence::Forged30) {
            cadence_.set_timer_count(run_.timer_phase);
            intervals = run_.initial_intervals;
        }
        first_frame_ = false;
    }
    std::uint32_t ticks = 0;
    for (std::uint32_t i = 0; i < intervals; ++i) ticks += cadence_.advance_outer_frame();
    ticks_before_frame_ = ticks_total_;
    ticks_total_ += ticks;
    now_ = static_cast<std::uint16_t>(now_ + ticks);
    out.clock_ticks += ticks;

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
            out.sfx.push_back(warning);
        }
        s.previous_warning_blink = blink;
    }
    // wait_while_clock_equals(frame_time) has already been satisfied: the
    // interval always contains at least one tick edge.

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
            out.sfx.push_back(e);
        }

        const std::uint16_t tick_clock = s.gameplay.clock;
        const GameplayTickResult tick = gameplay_tick(
            s.gameplay, s.persistent, config_, controls_, road_word, max_h, min_h,
            [](const GameplayState& state) { return gameplay_detail::timer_sound_playing(state); });
        s.gameplay = tick.state;
        ++s.physics_ticks;
        s.persistent = tick.persistent;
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

// One iteration of run_gameplay_road_end.
void RoadRun::road_end_frame(bool escape, RoadRunFrame& out) {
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
    // Wait for one timer change (the road-end cadence is one tick).
    now_ = static_cast<std::uint16_t>(now_ + 1u);
    out.clock_ticks += 1;
    ticks_before_frame_ = ticks_total_;
    ticks_total_ += 1;
    s.gameplay.clock = now_;
    s.gameplay.position.x += gameplay_detail::bits_from_i32(s.gameplay.forward_velocity);
}

} // namespace skyroads
