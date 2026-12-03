// Runs: recordings of one road, used for replays and ghosts alike.
//
// The authoritative gameplay step is a pure function of (state,
// persistent, config, controls, game clock): sound_busy is itself derived
// from state, and road/tunnel lookups come from the road data. A run
// therefore records, for every fixed 36.0043 Hz physics step, the controls
// the step applied and the game-clock value it saw. GameplayStepper replays
// a run through the same gameplay_tick the session uses, so a replay or a
// ghost reproduces the recorded run exactly (skyroads-verify ghost-check
// compares it with run_product_level).
//
// File format (.srrun), little-endian, chunked and versioned
// (docs/FORMATS.md):
//
//   magic "SRRUN" 1A 0D 0A, u32 format version (1)
//   chunks: 4-byte id, u32 payload length, payload
//     HEAD  road, road digest, options, recording time, state-hash version,
//           engine, edition content id, player, pack map id, sound device
//           and sound-off, gameplay rules version, pack id. Fields are only
//           ever appended; a reader takes those it knows.
//     INPT  per-tick controls (5 bits) and game-clock delta, run-length
//           encoded
//     CHKP  state hash every kRunCheckpointInterval ticks (desync check)
//     RSLT  exit, crash, ticks, finish ticks, fuel, oxygen, final hash
//     CRC   CRC-32 of every byte before this chunk; always last
//
// Chunks a reader does not know: one whose id starts with a lower-case
// letter is optional and skipped (seek snapshots, say); one starting with
// an upper-case letter changes how the run plays or reads (a practice
// start row, say), so a reader that does not know it refuses the file as
// made by a newer version. Seeking needs no snapshots today: re-simulating
// a whole road takes milliseconds.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "app_product.hpp"
#include "gameplay_session.hpp"
#include "roads_archive.hpp"

namespace skyroads {

inline constexpr std::uint32_t kRunFormatVersion = 1;
// The gameplay rules a run plays by. Raise it with any change to gameplay
// that would make a recorded run play differently (a physics fix, another
// edition's rules); a run of other rules is then replayed by those rules or
// reported, never shown desynchronised.
inline constexpr std::uint16_t kGameplayRulesVersion = 1;
inline constexpr std::uint32_t kRunCheckpointInterval = 36;  // about one second
// The longest run a file may hold (seven hours of play): a file claiming
// more is refused before anything is allocated for it.
inline constexpr std::uint32_t kRunMaxTicks = 1'000'000;

struct RunTick {
    std::uint8_t controls = 0;  // bit0 up, bit1 down, bit2 left, bit3 right, bit4 jump
    std::uint16_t clock = 0;    // game clock seen by the step
};

std::uint8_t pack_controls(const InputActions& actions);
InputActions unpack_controls(std::uint8_t packed);

// Content digest of a decoded road (config + cells): a run only plays on
// exactly the road it was recorded on.
std::uint64_t road_digest(const DecodedRoadLevel& level);

// Authoritative state hash (state_hash.hpp, versioned) of one step's result.
std::uint64_t run_state_hash(const GameplayState& state, const GameplayPersistent& persistent);

enum class RunExit : std::uint8_t { Completed = 0, Crashed = 1, Aborted = 2 };

struct RunRecord {
    // HEAD
    std::uint32_t road = 0;            // playable road 1..30 of a game; position for a pack map
    std::string map;                   // pack map id ("M0003"); empty for a game road
    std::uint64_t road_digest = 0;
    bool adjust_jumps = true;
    // The sound device and sound-off option the run was played with: they
    // decide when a bounce starts its sound (gameplay_sound.hpp). Runs from
    // before this field are Sound Blaster runs with the sound on.
    GameplaySoundDevice sound_device = GameplaySoundDevice::SoundBlaster;
    bool sound_silent = false;
    std::int64_t recorded_at = 0;      // seconds since the Unix epoch (UTC)
    std::string engine;                // build that recorded it
    std::string content_id;            // edition content id; empty if unknown
    std::string player;
    std::uint16_t state_hash_version = 0;
    std::uint16_t rules_version = kGameplayRulesVersion;  // runs from before the field: 1
    std::string pack;                  // the pack's id for a pack map; empty for a game road
    // INPT
    std::vector<RunTick> ticks;
    // CHKP: hash after ticks kRunCheckpointInterval, 2x, ...
    std::vector<std::uint64_t> checkpoints;
    // RSLT
    RunExit exit = RunExit::Aborted;
    std::uint16_t crash = 0;           // CrashType of a crashed run
    std::uint32_t finish_ticks = 0;    // steps to the road end; 0 unless completed
    std::uint16_t fuel = 0;            // at the end of the run
    std::uint16_t oxygen = 0;
    std::uint64_t final_hash = 0;      // after the last tick

    bool completed() const { return exit == RunExit::Completed; }
    GameplaySoundGate sound_gate() const { return {sound_device, sound_silent}; }
};

std::vector<std::uint8_t> encode_run(const RunRecord& run);
RunRecord decode_run(const std::vector<std::uint8_t>& bytes);  // throws std::runtime_error
// A run file for listing: std::nullopt for a file that is missing, damaged
// or from a newer version (decode_run says which).
std::optional<RunRecord> load_run(const std::filesystem::path& file);
void save_run(const std::filesystem::path& file, const RunRecord& run);  // write_file_atomic

// Native tick-level simulation of one road: the same initialization as
// initialize_gameplay_session and the same gameplay_tick as the session
// loop, driven one fixed step at a time by its caller.
class GameplayStepper {
public:
    explicit GameplayStepper(DecodedRoadLevel level, bool adjust_jumps = true,
                             GameplaySoundGate sound = {});

    // Runs one physics step; returns false once the road has ended.
    bool step(const InputActions& controls, std::uint16_t clock);

    const GameplayState& state() const { return session_.gameplay; }
    const GameplayPersistent& persistent() const { return session_.persistent; }
    const GameplayConfig& config() const { return config_; }
    std::uint32_t ticks() const { return ticks_; }
    bool finished() const { return finished_; }
    const DecodedRoadLevel& level() const { return level_; }
    // The sound effects the last step emitted, in order.
    const GameplaySfxTape& last_sfx() const { return last_sfx_; }

private:
    DecodedRoadLevel level_;
    GameplayConfig config_;
    GameplaySession session_;
    GameplaySfxTape last_sfx_{};
    GameplaySoundGate sound_;
    std::uint32_t ticks_ = 0;
    bool finished_ = false;
};

// Whether a run reproduces on a road: same road version, every checkpoint,
// the result and the final state.
struct RunCheck {
    bool ok = false;
    std::string problem;            // empty when ok
    std::uint32_t tick = 0;         // where it diverged
};
RunCheck check_run(const RunRecord& run, const DecodedRoadLevel& level);

// Records the run in progress (ProductRunRequest::tick_observer).
class RunRecorder final : public ProductTickObserver {
public:
    RunRecorder(std::uint32_t road, const DecodedRoadLevel& level, bool adjust_jumps,
                std::string content_id, std::string map = {}, GameplaySoundGate sound = {},
                std::string pack = {});

    void on_tick(const InputActions& controls, std::uint16_t clock,
                 const GameplayTickResult& result) override;

    // Completes the record from the run's outcome.
    void finish(const GameplaySessionResult& result);

    const RunRecord& record() const { return record_; }

private:
    RunRecord record_;
    GameplayState last_state_{};
    GameplayPersistent last_persistent_{};
};

} // namespace skyroads
