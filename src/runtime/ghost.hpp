// A ghost: a recorded run (normally your best on the road) driven beside the
// live run, one recorded tick for each tick the player runs. It shares the
// RoadRun tick stream through ProductTickObserver, so both start together
// and never drift: the ghost re-simulates its own recorded controls with
// GameplayStepper and needs no physics of its own.
//
// It also knows the ghost's time at every forward position, which gives the
// time ahead or behind the ghost at the player's position.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "app_product.hpp"
#include "replay.hpp"

namespace skyroads {

class GhostRun final : public ProductTickObserver {
public:
    // Returns nothing when the run does not reproduce on `level` (another
    // road version, damage), so a wrong ghost is never shown.
    static std::optional<GhostRun> make(RunRecord run, const DecodedRoadLevel& level);

    // One player tick: the ghost runs its next recorded tick.
    void on_tick(const InputActions& controls, std::uint16_t clock,
                 const GameplayTickResult& result) override;

    void restart();  // back to the start of the road (a retry)

    const RunRecord& run() const { return run_; }
    const GameplayState& state() const { return stepper_.state(); }
    bool sticky() const { return stepper_.persistent().sticky != 0; }
    std::uint32_t ticks() const { return stepper_.ticks(); }
    // The ghost's run is over (it finished or crashed); it stays where it
    // ended.
    bool done() const { return stepper_.finished() || stepper_.ticks() >= run_.ticks.size(); }

    // Ticks the ghost took to first reach forward position `forward`
    // (GameplayState::position.x); nothing if it never got there.
    std::optional<std::uint32_t> ticks_to_reach(std::uint32_t forward) const;
    // Player ticks minus the ghost's ticks at the player's position:
    // negative when ahead of the ghost.
    std::optional<std::int64_t> delta_ticks(std::uint32_t player_ticks, std::uint32_t player_forward) const;

private:
    GhostRun(RunRecord run, const DecodedRoadLevel& level, std::vector<std::uint32_t> forward);

    RunRecord run_;
    DecodedRoadLevel level_;
    GameplayStepper stepper_;
    // position.x after each tick (index t = after t + 1 ticks); never
    // decreasing, so ticks_to_reach is a binary search.
    std::vector<std::uint32_t> forward_;
};

} // namespace skyroads
