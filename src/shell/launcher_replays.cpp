// The launcher's replays: the runs kept for a road or a pack map.
#include "launcher.hpp"

#include <SDL3/SDL.h>

#include <ctime>
#include <exception>
#include <filesystem>
#include <system_error>
#include <utility>

#include "file_io.hpp"
#include "game_session.hpp"
#include "library.hpp"
#include "replay.hpp"
#include "replay_bar.hpp"
#include "run_library.hpp"

namespace shell {

namespace {

// "1 Dec 21:59"; the year only when it is not this year's.
std::string run_date(std::int64_t seconds) {
    auto local = [](std::time_t t) {
        std::tm tm{};
#if defined(_WIN32)
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        return tm;
    };
    const std::tm tm = local(static_cast<std::time_t>(seconds));
    const std::tm now = local(std::time(nullptr));
    char text[32];
    std::strftime(text, sizeof text, tm.tm_year == now.tm_year ? "%d %b %H:%M" : "%d %b %Y %H:%M", &tm);
    return text[0] == '0' ? text + 1 : text;
}

} // namespace

std::set<std::string> Launcher::slots_with_runs(const skyroads::LibraryEntry& entry) {
    std::set<std::string> slots;
    std::error_code ec;
    const auto dir = store_.installation_dir(entry) / "replays";
    for (const char* folder : {"best", "recent"}) {
        for (const auto& f : std::filesystem::directory_iterator(dir / folder, ec)) {
            const std::string name = skyroads::path_utf8(f.path().filename());
            const auto dash = name.find('-');
            if (dash != std::string::npos) slots.insert(name.substr(0, dash));
        }
    }
    return slots;
}

std::optional<skyroads::RunRecord> Launcher::run_to_watch(const std::string& id, std::size_t road) {
    const skyroads::LibraryEntry* entry = library_.find(id);
    const auto current = current_road(id, road);
    if (entry == nullptr || !current) return std::nullopt;
    return skyroads::RunLibrary(store_.installation_dir(*entry)).showcase(current->slot, current->level);
}

void Launcher::show_runs(const std::string& id, std::size_t road, std::size_t cursor) {
    const skyroads::LibraryEntry* entry = library_.find(id);
    const auto current = current_road(id, road);
    if (entry == nullptr || !current) return;
    const std::uint64_t digest = skyroads::road_digest(current->level);
    std::vector<skyroads::LauncherRun> list;
    for (const auto& f : skyroads::RunLibrary(store_.installation_dir(*entry)).list(current->slot)) {
        skyroads::LauncherRun r;
        r.path = skyroads::path_utf8(f.path);
        r.watchable = f.run.road_digest == digest;
        r.saved = f.kind == skyroads::RunFile::Kind::Saved;
        r.name = f.name;
        r.detail = skyroads::replay_outcome(f.run);
        const std::string when = run_date(f.run.recorded_at);
        switch (f.kind) {
        case skyroads::RunFile::Kind::Best:
            r.label = r.watchable ? "Best time (" + when + ")" : "Best of an older version";
            break;
        case skyroads::RunFile::Kind::Saved: r.label = f.name; break;
        case skyroads::RunFile::Kind::Recent: r.label = when; break;
        }
        if (!r.watchable && f.kind != skyroads::RunFile::Kind::Best) r.label += " (older version)";
        list.push_back(std::move(r));
    }
    view_.show_runs(id, road, "Replays: " + current->title, std::move(list), cursor);
}

void Launcher::run_action(const skyroads::LauncherCommand& command) {
    const skyroads::LibraryEntry* entry = library_.find(command.id);
    if (entry == nullptr) return;
    skyroads::RunLibrary runs(store_.installation_dir(*entry));
    const std::filesystem::path file = skyroads::path_from_utf8(command.path);
    // Where the run sits in the list now, to come back to it.
    std::size_t at = 0;
    if (const auto current = current_road(command.id, command.road)) {
        const auto all = runs.list(current->slot);
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (all[i].path == file) at = i;
        }
    }
    try {
        switch (command.run_action) {
        case skyroads::RunAction::Watch:
            if (auto run = skyroads::load_run(file)) {
                launch(command.id, 0, std::make_shared<const skyroads::RunRecord>(std::move(*run)));
            } else {
                view_.set_status("That replay couldn't be read");
            }
            break;
        case skyroads::RunAction::Race:
            if (auto run = skyroads::load_run(file)) {
                launch(command.id, command.road, nullptr,
                       std::make_shared<const skyroads::RunRecord>(std::move(*run)));
            } else {
                view_.set_status("That replay couldn't be read");
            }
            break;
        case skyroads::RunAction::Keep:
            if (auto run = skyroads::load_run(file)) {
                const auto kept = runs.save(*run);
                view_.set_status("Saved as " + skyroads::path_utf8(kept.stem()));
            }
            break;
        case skyroads::RunAction::Rename:
            runs.rename(file, command.text);
            view_.set_status("Replay renamed");
            break;
        case skyroads::RunAction::Delete:
            if (runs.remove(file)) view_.set_status("Replay deleted");
            refresh_completion();  // the road may have no run to watch now
            break;
        }
    } catch (const std::exception& error) {
        SDL_Log("replay change failed: %s", error.what());
        view_.set_status(error.what());
    }
    platform_.set_text_input(false);
    if (!platform_.quitting()) show_runs(command.id, command.road, at);
}

} // namespace shell
