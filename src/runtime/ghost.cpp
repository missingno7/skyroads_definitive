#include "ghost.hpp"

#include <algorithm>
#include <utility>

namespace skyroads {

std::optional<GhostRun> GhostRun::make(RunRecord run, const DecodedRoadLevel& level) {
    if (run.ticks.empty() || !check_run(run, level).ok) return std::nullopt;
    // The forward position after every tick, as the furthest reached so far
    // (the ship never drives backwards; this keeps the table sorted anyway).
    std::vector<std::uint32_t> forward;
    forward.reserve(run.ticks.size());
    GameplayStepper stepper(level, run.adjust_jumps, run.sound_gate());
    std::uint32_t furthest = 0;
    for (const RunTick& tick : run.ticks) {
        stepper.step(unpack_controls(tick.controls), tick.clock);
        furthest = std::max(furthest, stepper.state().position.x);
        forward.push_back(furthest);
        if (stepper.finished()) break;
    }
    return GhostRun(std::move(run), level, std::move(forward));
}

GhostRun::GhostRun(RunRecord run, const DecodedRoadLevel& level, std::vector<std::uint32_t> forward)
    : run_(std::move(run)),
      level_(level),
      stepper_(level_, run_.adjust_jumps, run_.sound_gate()),
      forward_(std::move(forward)) {}

void GhostRun::on_tick(const InputActions& controls, std::uint16_t clock, const GameplayTickResult& result) {
    (void)controls;
    (void)clock;
    (void)result;
    if (done()) return;
    const RunTick& tick = run_.ticks[stepper_.ticks()];
    stepper_.step(unpack_controls(tick.controls), tick.clock);
}

void GhostRun::restart() { stepper_ = GameplayStepper(level_, run_.adjust_jumps, run_.sound_gate()); }

std::optional<std::uint32_t> GhostRun::ticks_to_reach(std::uint32_t forward) const {
    const auto at = std::lower_bound(forward_.begin(), forward_.end(), forward);
    if (at == forward_.end()) return std::nullopt;
    return static_cast<std::uint32_t>(at - forward_.begin()) + 1u;
}

std::optional<std::int64_t> GhostRun::delta_ticks(std::uint32_t player_ticks, std::uint32_t player_forward) const {
    const auto ghost = ticks_to_reach(player_forward);
    if (!ghost) return std::nullopt;
    return std::int64_t(player_ticks) - std::int64_t(*ghost);
}

} // namespace skyroads
