// GhostRun: a recorded run driven beside the live run, one recorded tick per
// player tick, and the time gap at the player's position. A synthetic flat
// road keeps it free of game data.
#include <cstdint>
#include <iostream>
#include <stdexcept>

#include "ghost.hpp"
#include "state_hash.hpp"

using namespace skyroads;

namespace {

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

DecodedRoadLevel flat_road(std::size_t rows) {
    DecodedRoadLevel level;
    level.archive_index = 1;
    level.config.gravity = 8;
    level.config.fuel_distance = 200;
    level.config.oxygen_time = 42;
    RoadRow row{};
    row.fill(0x0101);
    level.rows.assign(rows, row);
    return level;
}

// Controls for tick i: idle for `wait` ticks, then full throttle.
std::uint8_t controls_at(std::uint32_t i, std::uint32_t wait) { return i < wait ? 0x00 : 0x01; }

RunRecord simulate(const DecodedRoadLevel& level, std::uint32_t wait) {
    GameplayStepper stepper(level, true);
    RunRecord r;
    r.road = 1;
    r.road_digest = road_digest(level);
    r.state_hash_version = kStateHashVersion;
    for (std::uint32_t i = 0; i < 4000 && !stepper.finished(); ++i) {
        const std::uint8_t c = controls_at(i, wait);
        const std::uint16_t clock = std::uint16_t(i + 1);
        stepper.step(unpack_controls(c), clock);
        r.ticks.push_back({c, clock});
        if (r.ticks.size() % kRunCheckpointInterval == 0) {
            r.checkpoints.push_back(run_state_hash(stepper.state(), stepper.persistent()));
        }
    }
    r.finish_ticks = stepper.finished() ? stepper.ticks() : 0;
    r.exit = stepper.finished() ? RunExit::Completed : RunExit::Crashed;
    r.fuel = stepper.state().fuel;
    r.oxygen = stepper.state().oxygen;
    r.final_hash = run_state_hash(stepper.state(), stepper.persistent());
    return r;
}

} // namespace

int main() {
    try {
        const DecodedRoadLevel road = flat_road(60);
        const RunRecord best = simulate(road, 0);
        check(best.completed(), "the flat road is finished at full throttle");

        check(!GhostRun::make(best, flat_road(61)), "no ghost on another road version");
        RunRecord damaged = best;
        damaged.ticks[40].controls ^= 0x10;
        check(!GhostRun::make(damaged, road), "no ghost from a run that does not reproduce");

        auto ghost = GhostRun::make(best, road);
        check(ghost.has_value(), "a ghost of the best run");

        // The player drives the same run: the ghost matches it tick for tick
        // and the gap is zero wherever the ship moved on.
        GameplayStepper player(road, true);
        std::uint32_t previous_x = 0;
        bool zero_gap = true;
        for (std::uint32_t i = 0; i < best.ticks.size(); ++i) {
            const RunTick& t = best.ticks[i];
            player.step(unpack_controls(t.controls), t.clock);
            ghost->on_tick(unpack_controls(t.controls), t.clock, {});
            check(ghost->ticks() == i + 1, "one ghost tick per player tick");
            check(run_state_hash(ghost->state(), {}) == run_state_hash(player.state(), {}),
                  "the ghost is where the same run is");
            const std::uint32_t x = player.state().position.x;
            if (x > previous_x) {
                const auto gap = ghost->delta_ticks(i + 1, x);
                zero_gap = zero_gap && gap && *gap == 0;
            }
            previous_x = x;
        }
        check(zero_gap, "no gap against the same run");
        check(ghost->done(), "the ghost's run ends with it");
        ghost->on_tick({}, 0, {});
        check(ghost->ticks() == best.ticks.size(), "a finished ghost stays where it ended");

        // A player who waits 30 ticks at the start is behind by about that,
        // all the way; once past the ghost's furthest point there is no gap.
        ghost->restart();
        check(ghost->ticks() == 0 && !ghost->done(), "restart");
        const RunRecord late = simulate(road, 30);
        GameplayStepper slow(road, true);
        std::int64_t last_gap = 0;
        for (std::uint32_t i = 0; i < late.ticks.size(); ++i) {
            const RunTick& t = late.ticks[i];
            slow.step(unpack_controls(t.controls), t.clock);
            ghost->on_tick(unpack_controls(t.controls), t.clock, {});
            if (i > 60) {
                const auto gap = ghost->delta_ticks(i + 1, slow.state().position.x);
                if (gap) last_gap = *gap;
                check(!gap || (*gap >= 25 && *gap <= 31), "behind by the wait");
            }
        }
        check(last_gap >= 25, "the gap is shown to the end");
        check(!ghost->ticks_to_reach(UINT32_MAX), "past the ghost's furthest point");
        check(ghost->ticks_to_reach(0) == 1u, "the start is reached at once");

        std::cout << "PASS ghost ticks=" << best.ticks.size() << " gap=" << last_gap << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL ghost: " << error.what() << '\n';
        return 1;
    }
}
