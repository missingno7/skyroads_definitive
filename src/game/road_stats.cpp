#include "road_stats.hpp"

#include <cstdio>
#include <fstream>
#include <sstream>

#include "file_format.hpp"
#include "json.hpp"

namespace skyroads {

RoadStats::RoadStats(std::filesystem::path file) : file_(std::move(file)) { load(); }

namespace {
std::string hex64(std::uint64_t v) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(v));
    return text;
}
} // namespace

void RoadStats::load() {
    roads_ = {};
    unknown_ = Json::object();
    newer_format_ = false;
    if (file_.empty()) return;
    std::ifstream in(file_, std::ios::binary);
    if (!in) return;
    std::stringstream text;
    text << in.rdbuf();
    try {
        const Json j = Json::parse(text.str());
        newer_format_ = format_version(j["format"].as_string(""), "skyroads-road-stats") > 1;
        for (const auto& [key, value] : j.members()) {
            if (key != "format" && key != "written_by" && key != "tick_rate_hz" && key != "roads") {
                unknown_[key] = value;
            }
        }
        const Json& roads = j["roads"];
        if (roads.is_object()) {
            for (const auto& [key, r] : roads.members()) {
                if (!r.is_object()) continue;
                RoadRecord& out = roads_[key];
                out.attempts = std::uint32_t(r["attempts"].as_int());
                out.completions = std::uint32_t(r["completions"].as_int());
                out.best_ticks = std::uint32_t(r["best_ticks"].as_int());
                out.last_ticks = std::uint32_t(r["last_ticks"].as_int());
                out.road_digest = std::strtoull(r["road_digest"].as_string("0").c_str(), nullptr, 16);
                out.unknown = Json::object();
                for (const auto& [name, value] : r.members()) {
                    if (name != "attempts" && name != "completions" && name != "best_ticks" &&
                        name != "last_ticks" && name != "road_digest") {
                        out.unknown[name] = value;
                    }
                }
            }
        }
    } catch (const std::exception&) {
        roads_ = {};  // corrupt stats never block play
    }
}

void RoadStats::save() const {
    if (file_.empty() || newer_format_) return;
    Json j = Json::object();
    j["format"] = "skyroads-road-stats/1";
    j["written_by"] = written_by();
    j["tick_rate_hz"] = kGameTicksPerSecond;
    Json roads = Json::object();
    for (const auto& [key, r] : roads_) {
        if (r.attempts == 0 && r.completions == 0) continue;
        Json o = Json::object();
        o["attempts"] = std::uint64_t(r.attempts);
        o["completions"] = std::uint64_t(r.completions);
        o["best_ticks"] = std::uint64_t(r.best_ticks);
        o["last_ticks"] = std::uint64_t(r.last_ticks);
        if (r.road_digest) o["road_digest"] = hex64(r.road_digest);
        if (r.unknown.is_object()) {
            for (const auto& [name, value] : r.unknown.members()) {
                if (!o.contains(name)) o[name] = value;
            }
        }
        roads[key] = o;
    }
    j["roads"] = roads;
    if (unknown_.is_object()) {
        for (const auto& [key, value] : unknown_.members()) {
            if (!j.contains(key)) j[key] = value;
        }
    }
    std::filesystem::create_directories(file_.parent_path());
    const auto tmp = file_.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << j.dump() << '\n';
    }
    std::filesystem::rename(tmp, file_);
}

const RoadRecord& RoadStats::road(const std::string& key, std::uint64_t digest) const {
    static const RoadRecord none{};
    const auto it = roads_.find(key);
    if (it == roads_.end()) return none;
    if (digest != 0 && it->second.road_digest != 0 && it->second.road_digest != digest) return none;
    return it->second;
}

bool RoadStats::record(const std::string& key, bool completed, std::uint32_t ticks, std::uint64_t digest) {
    RoadRecord& r = roads_[key];
    if (digest != 0 && r.road_digest != 0 && r.road_digest != digest) r = RoadRecord{};
    if (digest != 0) r.road_digest = digest;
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
