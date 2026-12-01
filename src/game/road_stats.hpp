// Per-installation road statistics kept beside (never inside) a game
// distribution: attempts, completions and best completion time. The
// original SKYROADS.CFG completion counter remains the authoritative
// "finished" count shown by the original road grid; these are additions.
// Roads are keyed "1".."30" for a game and by map id ("M0003") for a pack.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>

namespace skyroads {

inline constexpr double kGameTicksPerSecond = 1193182.0 / 6628.0 / 5.0;  // 36.0043

struct RoadRecord {
    std::uint32_t attempts = 0;
    std::uint32_t completions = 0;
    std::uint32_t best_ticks = 0;   // 0 = never completed
    std::uint32_t last_ticks = 0;
};

class RoadStats {
public:
    static constexpr std::size_t kRoads = 30;

    explicit RoadStats(std::filesystem::path file = {});
    void load();
    void save() const;  // atomic; no-op without a path

    const RoadRecord& road(const std::string& key) const;
    const RoadRecord& road(std::size_t index) const { return road(std::to_string(index + 1)); }
    // Returns true when `ticks` set a new best time.
    bool record(const std::string& key, bool completed, std::uint32_t ticks);
    bool record(std::size_t index, bool completed, std::uint32_t ticks) {
        return record(std::to_string(index + 1), completed, ticks);
    }

    static std::string format_ticks(std::uint32_t ticks);  // "1:23.45"

private:
    std::filesystem::path file_;
    std::map<std::string, RoadRecord> roads_;
};

} // namespace skyroads
