// Per-installation replay storage, beside (never inside) a game
// distribution:
//
//   <installation>/replays/best/ROAD07-<road digest>.srrun  fastest finish
//   <installation>/replays/recent/ROAD07-<time>.srrun       last runs per road
//   <installation>/replays/saved/Road 07 <date time>.srrun  kept by the player
//
// A road's slot is "ROAD07" for a game road and the map id ("M0003") for a
// pack map (run_slot()).
//
// The best run is keyed by the road's digest, so an edited road starts a
// new best while runs of the previous version stay on disk.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>

#include "replay.hpp"

namespace skyroads {

// The slot a run belongs to: its pack map, else its game road.
std::string run_slot(const RunRecord& run);
std::string road_slot(std::uint32_t road);

class RunLibrary {
public:
    static constexpr std::size_t kRecentPerRoad = 5;

    explicit RunLibrary(std::filesystem::path installation_dir);

    std::filesystem::path best_path(const std::string& slot, std::uint64_t digest) const;
    std::optional<RunRecord> best(const std::string& slot, std::uint64_t digest) const;

    // Keeps a completed run as the road's best when it is strictly faster
    // than the stored one (or there is none). Returns true when kept.
    bool offer_best(const RunRecord& run);

    // Adds a finished or crashed run to the road's recent runs, dropping
    // the oldest beyond kRecentPerRoad.
    void add_recent(const RunRecord& run);

    // The run to show for a road: its best, else the newest recent or
    // saved run of this road version. Only runs that reproduce on `level`
    // (check_run) are returned.
    std::optional<RunRecord> showcase(const std::string& slot, const DecodedRoadLevel& level) const;

    // Keeps a run in saved/; returns its file.
    std::filesystem::path save(const RunRecord& run);

    const std::filesystem::path& directory() const { return dir_; }

private:
    std::filesystem::path dir_;  // <installation>/replays
};

} // namespace skyroads
