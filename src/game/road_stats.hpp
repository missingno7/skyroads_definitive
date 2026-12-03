// Per-installation road statistics kept beside (never inside) a game
// distribution: attempts, completions and best completion time. The
// original SKYROADS.CFG completion counter remains the authoritative
// "finished" count shown by the original road grid; these are additions.
// Roads are keyed "1".."30" for a game and by map id ("M0003") for a pack.
// A record also keeps the road's digest: a map edited since is another
// road, so its old record does not count for it.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>

#include "json.hpp"

namespace skyroads {

inline constexpr double kGameTicksPerSecond = 1193182.0 / 6628.0 / 5.0;  // 36.0043

struct RoadRecord {
    std::uint32_t attempts = 0;
    std::uint32_t completions = 0;
    std::uint32_t best_ticks = 0;   // 0 = never completed
    std::uint32_t last_ticks = 0;
    std::uint64_t road_digest = 0;  // the road these are for; 0 = not known
    Json unknown;                   // keys this version does not know
};

class RoadStats {
public:
    static constexpr std::size_t kRoads = 30;

    explicit RoadStats(std::filesystem::path file = {});
    void load();
    // Replaces the file (write_file_atomic); no-op without a path or when
    // the file must be kept. Throws when it cannot be written.
    void save() const;

    // `digest` (road_digest of the road as it is now; 0 = any): a record of
    // another version of the road is no record for this one.
    const RoadRecord& road(const std::string& key, std::uint64_t digest = 0) const;
    const RoadRecord& road(std::size_t index) const { return road(std::to_string(index + 1)); }
    // Returns true when `ticks` set a new best time. A record of another
    // version of the road starts again.
    bool record(const std::string& key, bool completed, std::uint32_t ticks, std::uint64_t digest = 0);
    bool record(std::size_t index, bool completed, std::uint32_t ticks) {
        return record(std::to_string(index + 1), completed, ticks);
    }

    static std::string format_ticks(std::uint32_t ticks);  // "1:23.45"

    // The file is of a newer format version or could not be read: it is
    // never written over.
    bool keep_file() const { return keep_file_; }
    // What was wrong with the file when it was loaded (for the log).
    const std::string& load_problem() const { return load_problem_; }

private:
    std::filesystem::path file_;
    std::map<std::string, RoadRecord> roads_;
    Json unknown_;               // top-level keys this version does not know
    bool keep_file_ = false;
    std::string load_problem_;
};

} // namespace skyroads
