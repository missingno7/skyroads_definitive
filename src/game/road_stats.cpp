#include "road_stats.hpp"

#include <cstdio>
#include <fstream>
#include <sstream>

#include "json.hpp"

namespace skyroads {

RoadStats::RoadStats(std::filesystem::path file) : file_(std::move(file)) { load(); }

void RoadStats::load() {
    roads_ = {};
    if (file_.empty()) return;
    std::ifstream in(file_, std::ios::binary);
    if (!in) return;
    std::stringstream text;
    text << in.rdbuf();
    try {
        const Json j = Json::parse(text.str());
        const Json& roads = j["roads"];
        if (roads.is_object()) {
            for (const auto& [key, r] : roads.members()) {
                if (!r.is_object()) continue;
                RoadRecord& out = roads_[key];
                out.attempts = std::uint32_t(r["attempts"].as_int());
                out.completions = std::uint32_t(r["completions"].as_int());
                out.best_ticks = std::uint32_t(r["best_ticks"].as_int());
                out.last_ticks = std::uint32_t(r["last_ticks"].as_int());
            }
        }
    } catch (const std::exception&) {
        roads_ = {};  // corrupt stats never block play
    }
}

void RoadStats::save() const {
    if (file_.empty()) return;
    Json j = Json::object();
    j["format"] = "skyroads-road-stats/1";
    j["tick_rate_hz"] = kGameTicksPerSecond;
    Json roads = Json::object();
    for (const auto& [key, r] : roads_) {
        if (r.attempts == 0 && r.completions == 0) continue;
        Json o = Json::object();
        o["attempts"] = std::uint64_t(r.attempts);
        o["completions"] = std::uint64_t(r.completions);
        o["best_ticks"] = std::uint64_t(r.best_ticks);
        o["last_ticks"] = std::uint64_t(r.last_ticks);
        roads[key] = o;
    }
    j["roads"] = roads;
    std::filesystem::create_directories(file_.parent_path());
    const auto tmp = file_.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << j.dump() << '\n';
    }
    std::filesystem::rename(tmp, file_);
}

const RoadRecord& RoadStats::road(const std::string& key) const {
    static const RoadRecord none{};
    const auto it = roads_.find(key);
    return it == roads_.end() ? none : it->second;
}

bool RoadStats::record(const std::string& key, bool completed, std::uint32_t ticks) {
    RoadRecord& r = roads_[key];
    ++r.attempts;
    if (!completed) return false;
    ++r.completions;
    r.last_ticks = ticks;
    if (r.best_ticks == 0 || ticks < r.best_ticks) {
        r.best_ticks = ticks;
        return true;
    }
    return false;
}

std::string RoadStats::format_ticks(std::uint32_t ticks) {
    if (ticks == 0) return "--:--.--";
    const double seconds = double(ticks) / kGameTicksPerSecond;
    const int minutes = int(seconds / 60.0);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d:%05.2f", minutes, seconds - minutes * 60.0);
    return buf;
}

} // namespace skyroads
