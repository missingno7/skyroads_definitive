#include "run_library.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include "file_format.hpp"
#include "file_io.hpp"

namespace skyroads {

namespace {


std::tm local_time(std::int64_t seconds) {
    const std::time_t t = static_cast<std::time_t>(seconds);
    std::tm out{};
#if defined(_WIN32)
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}

std::string stamp(std::int64_t seconds, const char* format) {
    const std::tm tm = local_time(seconds);
    char text[64];
    std::strftime(text, sizeof text, format, &tm);
    return text;
}

// First free name: "<stem>.srrun", "<stem> (2).srrun", ...
std::filesystem::path unique_file(const std::filesystem::path& dir, const std::string& stem) {
    std::filesystem::path file = dir / (stem + ".srrun");
    for (int n = 2; std::filesystem::exists(file); ++n) {
        file = dir / (stem + " (" + std::to_string(n) + ").srrun");
    }
    return file;
}

} // namespace

std::string road_slot(std::uint32_t road) {
    char text[16];
    std::snprintf(text, sizeof text, "ROAD%02u", static_cast<unsigned>(road));
    return text;
}

std::string run_slot(const RunRecord& run) { return run.map.empty() ? road_slot(run.road) : run.map; }

RunLibrary::RunLibrary(std::filesystem::path installation_dir)
    : dir_(std::move(installation_dir) / "replays") {}

std::filesystem::path RunLibrary::best_path(const std::string& slot, std::uint64_t digest) const {
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(digest));
    return dir_ / "best" / (slot + "-" + hex + ".srrun");
}

std::optional<RunRecord> RunLibrary::best(const std::string& slot, std::uint64_t digest) const {
    auto run = load_run(best_path(slot, digest));
    if (!run || run_slot(*run) != slot || run->road_digest != digest || !run->completed()) return std::nullopt;
    return run;
}

bool RunLibrary::offer_best(const RunRecord& run) {
    if (!run.completed() || run.finish_ticks == 0) return false;
    const std::filesystem::path file = best_path(run_slot(run), run.road_digest);
    // The stored best as it is on disk: a run of a newer version is never
    // written over, and a damaged file is kept beside the new best.
    if (const auto bytes = read_file_if_exists(file)) {
        try {
            const RunRecord current = decode_run(*bytes);
            if (current.completed() && current.finish_ticks <= run.finish_ticks) return false;
        } catch (const NewerVersionError&) {
            return false;
        } catch (const std::exception&) {
            if (set_aside_corrupt(file).empty()) return false;
        }
    }
    save_run(file, run);
    return true;
}

void RunLibrary::add_recent(const RunRecord& run) {
    if (run.exit == RunExit::Aborted || run.ticks.empty()) return;
    const std::filesystem::path dir = dir_ / "recent";
    const std::string prefix = run_slot(run) + "-";
    save_run(unique_file(dir, prefix + stamp(run.recorded_at, "%Y%m%d-%H%M%S")), run);

    // Names sort by time; drop the oldest of this road beyond the limit.
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        const std::string name = e.path().filename().string();
        if (name.rfind(prefix, 0) == 0 && e.path().extension() == ".srrun") files.push_back(e.path());
    }
    std::sort(files.begin(), files.end());
    while (files.size() > kRecentPerRoad) {
        std::filesystem::remove(files.front(), ec);
        files.erase(files.begin());
    }
}

std::optional<RunRecord> RunLibrary::showcase(const std::string& slot, const DecodedRoadLevel& level) const {
    const std::uint64_t digest = road_digest(level);
    if (auto run = best(slot, digest)) {
        if (check_run(*run, level).ok) return run;
    }
    std::optional<RunRecord> newest;
    std::error_code ec;
    for (const char* folder : {"recent", "saved"}) {
        for (const auto& e : std::filesystem::directory_iterator(dir_ / folder, ec)) {
            if (e.path().extension() != ".srrun") continue;
            auto run = load_run(e.path());
            if (!run || run_slot(*run) != slot || run->road_digest != digest || run->ticks.empty()) continue;
            if (newest && run->recorded_at <= newest->recorded_at) continue;
            if (!check_run(*run, level).ok) continue;
            newest = std::move(run);
        }
    }
    return newest;
}

std::vector<RunFile> RunLibrary::list(const std::string& slot) const {
    std::vector<RunFile> out;
    std::error_code ec;
    const std::pair<const char*, RunFile::Kind> folders[] = {
        {"best", RunFile::Kind::Best}, {"saved", RunFile::Kind::Saved}, {"recent", RunFile::Kind::Recent}};
    for (const auto& [folder, kind] : folders) {
        std::vector<RunFile> found;
        for (const auto& e : std::filesystem::directory_iterator(dir_ / folder, ec)) {
            if (e.path().extension() != ".srrun") continue;
            auto run = load_run(e.path());
            if (!run || run_slot(*run) != slot) continue;
            RunFile f;
            f.kind = kind;
            f.path = e.path();
            if (kind == RunFile::Kind::Saved) f.name = e.path().stem().string();
            f.run = std::move(*run);
            found.push_back(std::move(f));
        }
        std::sort(found.begin(), found.end(), [](const RunFile& a, const RunFile& b) {
            if (a.run.recorded_at != b.run.recorded_at) return a.run.recorded_at > b.run.recorded_at;
            return a.path < b.path;
        });
        for (auto& f : found) out.push_back(std::move(f));
    }
    return out;
}

namespace {

bool inside(const std::filesystem::path& dir, const std::filesystem::path& file) {
    std::error_code ec;
    const auto base = std::filesystem::weakly_canonical(dir, ec);
    const auto full = std::filesystem::weakly_canonical(file, ec);
    if (ec) return false;
    const auto rel = full.lexically_relative(base);
    return !rel.empty() && *rel.begin() != ".." && full.extension() == ".srrun";
}

} // namespace

bool RunLibrary::remove(const std::filesystem::path& file) {
    if (!inside(dir_, file)) return false;
    std::error_code ec;
    return std::filesystem::remove(file, ec);
}

std::filesystem::path RunLibrary::rename(const std::filesystem::path& file, const std::string& name) {
    if (!inside(dir_ / "saved", file)) throw std::runtime_error("Only saved replays can be renamed");
    std::string clean;
    for (const char c : name) {
        const bool bad = static_cast<unsigned char>(c) < 32 || std::string("<>:\"/\\|?*").find(c) != std::string::npos;
        clean += bad ? '_' : c;
    }
    while (!clean.empty() && (clean.back() == ' ' || clean.back() == '.')) clean.pop_back();
    while (!clean.empty() && clean.front() == ' ') clean.erase(clean.begin());
    if (clean.empty()) throw std::runtime_error("The name is empty");
    if (clean == file.stem().string()) return file;
    const std::filesystem::path target = unique_file(dir_ / "saved", clean);
    std::filesystem::rename(file, target);
    return target;
}

std::filesystem::path RunLibrary::save(const RunRecord& run) {
    char road[16];
    std::snprintf(road, sizeof road, "Road %02u", static_cast<unsigned>(run.road));
    const std::string name = run.map.empty() ? std::string(road) : run.map;
    const std::filesystem::path file =
        unique_file(dir_ / "saved", name + " " + stamp(run.recorded_at, "%Y-%m-%d %H-%M-%S"));
    save_run(file, run);
    return file;
}

} // namespace skyroads
