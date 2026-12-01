// RoadStats persistence and best-time bookkeeping.
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <stdexcept>

#include "road_stats.hpp"

using skyroads::RoadStats;

namespace {
void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}
} // namespace

int main(int argc, char** argv) {
    try {
        const std::filesystem::path dir =
            argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::temp_directory_path();
        std::filesystem::create_directories(dir);
        const auto file = dir / "road_stats_test.json";
        std::filesystem::remove(file);
        {
            RoadStats stats(file);
            check(stats.road(4).attempts == 0, "fresh stats");
            check(!stats.record(4, false, 500), "crash is not a best");
            check(stats.record(4, true, 1800), "first completion is a best");
            check(!stats.record(4, true, 1900), "slower is not a best");
            check(stats.record(4, true, 1700), "faster is a best");
            stats.save();
        }
        RoadStats loaded(file);
        const auto& r = loaded.road(4);
        check(r.attempts == 4 && r.completions == 3, "counts persist");
        check(r.best_ticks == 1700 && r.last_ticks == 1700, "times persist");
        check(loaded.road(0).attempts == 0, "other roads untouched");
        check(RoadStats::format_ticks(0) == "--:--.--", "empty time");
        // 36.0043 Hz: 2160 ticks is just under 60 s.
        check(RoadStats::format_ticks(2160) == "0:59.99", "time format");
        std::filesystem::remove(file);
        std::cout << "PASS road-stats\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL road-stats: " << error.what() << '\n';
        return 1;
    }
}
