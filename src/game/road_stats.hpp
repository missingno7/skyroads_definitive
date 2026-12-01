// Per-installation road statistics kept beside (never inside) a game
// distribution: attempts, completions and best completion time. The
// original SKYROADS.CFG completion counter remains the authoritative
// "finished" count shown by the original road grid; these are additions.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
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

    const RoadRecord& road(std::size_t index) const { return roads_.at(index); }
    // Returns true when `ticks` set a new best time.
    bool record(std::size_t index, bool completed, std::uint32_t ticks);

    static std::string format_ticks(std::uint32_t ticks);  // "1:23.45"

private:
    std::filesystem::path file_;
    std::array<RoadRecord, kRoads> roads_{};
};

} // namespace skyroads
