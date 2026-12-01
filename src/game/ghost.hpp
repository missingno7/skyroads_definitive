// Ghost runs: per-tick recordings of a player's road and a native,
// steppable re-simulation of them.
//
// The authoritative gameplay step is a pure function of (state,
// persistent, config, controls, game clock): sound_busy is itself derived
// from state, and road/tunnel lookups come from the road data. A ghost tape
// therefore records, for every fixed 36.0043 Hz physics step, the controls
// the session applied and the game-clock value the step saw. GameplayStepper
// replays a tape through the same gameplay_tick the session uses, so a ghost
// reproduces the recorded run exactly (verified by skyroads-verify
// ghost-check against run_product_level).
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "app_product.hpp"
#include "gameplay_session.hpp"
#include "roads_archive.hpp"
#include "tunnel_profile.hpp"

namespace skyroads {

struct GhostTick {
    std::uint8_t controls = 0;  // bit0 up, bit1 down, bit2 left, bit3 right, bit4 jump
    std::uint16_t clock = 0;    // game clock seen by the step
};

std::uint8_t ghost_pack(const InputActions& actions);
InputActions ghost_unpack(std::uint8_t packed);

// Content digest of a decoded road (config + cells): a ghost only plays on
// exactly the road it was recorded on.
std::uint64_t ghost_road_digest(const DecodedRoadLevel& level);

struct GhostTape {
    std::uint32_t road = 0;           // playable road 1..30
    std::uint64_t road_digest = 0;
    bool adjust_jumps = true;
    std::uint32_t finish_ticks = 0;   // physics steps to the road end
    std::vector<GhostTick> ticks;
};

std::vector<std::uint8_t> encode_ghost(const GhostTape& tape);
GhostTape decode_ghost(const std::vector<std::uint8_t>& bytes);  // throws
std::optional<GhostTape> load_ghost(const std::filesystem::path& file);
void save_ghost(const std::filesystem::path& file, const GhostTape& tape);

// Native tick-level simulation of one road: the same initialization as
// initialize_gameplay_session and the same gameplay_tick as the session
// loop, driven one fixed step at a time by its caller.
class GameplayStepper {
public:
    explicit GameplayStepper(DecodedRoadLevel level, bool adjust_jumps = true);

    // Runs one physics step; returns false once the road has ended.
    bool step(const InputActions& controls, std::uint16_t clock);

    const GameplayState& state() const { return session_.gameplay; }
    const GameplayPersistent& persistent() const { return session_.persistent; }
    const GameplayConfig& config() const { return config_; }
    std::uint32_t ticks() const { return ticks_; }
    bool finished() const { return finished_; }
    const DecodedRoadLevel& level() const { return level_; }

private:
    DecodedRoadLevel level_;
    GameplayConfig config_;
    GameplaySession session_;
    std::uint32_t ticks_ = 0;
    bool finished_ = false;
};

// Records the current run and steps an optional ghost in lockstep with it.
class GhostSession final : public ProductTickObserver {
public:
    GhostSession(std::uint32_t road, const DecodedRoadLevel& level, bool adjust_jumps,
                 std::optional<GhostTape> ghost);

    void on_tick(const InputActions& controls, std::uint16_t clock,
                 const GameplayTickResult& result) override;

    const GhostTape& recording() const { return recording_; }
    bool road_completed() const { return completed_; }

    bool ghost_active() const { return stepper_.has_value(); }
    // Ghost state after as many steps as the player has taken (frozen at
    // the end of its tape).
    const GameplayState* ghost_state() const;
    const GameplayState* ghost_previous_state() const;
    bool ghost_finished() const;
    std::uint32_t ghost_finish_ticks() const { return ghost_ ? ghost_->finish_ticks : 0; }

private:
    GhostTape recording_;
    bool completed_ = false;
    std::optional<GhostTape> ghost_;
    std::optional<GameplayStepper> stepper_;
    GameplayState previous_{};
    std::size_t cursor_ = 0;
};

} // namespace skyroads
