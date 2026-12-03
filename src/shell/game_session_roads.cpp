// Roads of a game and maps of a pack played from the launcher: the road
// loop with its pause menu and results card, the run timer and the ghost,
// and the statistics and replays kept for each run.
#include "game_session.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <exception>
#include <utility>

#include "file_io.hpp"
#include "gameplay_core.hpp"
#include "gameplay_session.hpp"
#include "gameplay_visual_assets.hpp"
#include "ghost.hpp"
#include "menu_view.hpp"
#include "overlay_menus.hpp"
#include "pack.hpp"
#include "process_slab.hpp"
#include "product_input.hpp"
#include "product_platform.hpp"
#include "replay.hpp"
#include "road_format.hpp"
#include "road_run.hpp"
#include "road_stats.hpp"
#include "roads_archive.hpp"
#include "run_library.hpp"
#include "settings.hpp"
#include "ui_canvas.hpp"

namespace shell {

namespace {

using skyroads::ProductAction;

// Ticks of the run so far (the observer sees every one).
struct TickCount final : skyroads::ProductTickObserver {
    std::uint32_t count = 0;
    void on_tick(const skyroads::InputActions&, std::uint16_t, const skyroads::GameplayTickResult&) override {
        ++count;
    }
};

// The run timer at the top of the view: the time so far and the gap to
// the ghost at the same point of the road (green ahead, red behind).
class RunHud {
public:
    void draw(std::uint32_t ticks, std::optional<std::int64_t> gap, int window_height) {
        const int s = std::max(1, window_height / 300);
        const std::string time = skyroads::RoadStats::format_ticks(ticks ? ticks : 1u);
        std::string delta;
        skyroads::Rgba colour = skyroads::rgb(0xf2f2ff);
        if (gap) {
            const double seconds = double(*gap) / skyroads::kGameTicksPerSecond;
            char text[24];
            std::snprintf(text, sizeof text, "%+.2f", seconds);
            delta = text;
            colour = *gap < 0 ? skyroads::rgb(0x6fff9a) : *gap > 0 ? skyroads::rgb(0xff6f6f)
                                                                   : skyroads::rgb(0xf2f2ff);
        }
        const int pad = 4 * s;
        const int gap_w = delta.empty() ? 0 : 8 * s + skyroads::UiCanvas::text_width("+00.00", s);
        const int w = pad * 2 + skyroads::UiCanvas::text_width("00:00.00", s) + gap_w;
        const int h = pad * 2 + 8 * s;
        if (canvas_.width() != w || canvas_.height() != h) canvas_.resize(w, h);
        canvas_.clear(skyroads::rgb(0x0b0d26));
        canvas_.frame({0, 0, w, h}, skyroads::rgb(0x3fd0ff, 120), std::max(1, s / 2));
        canvas_.text(pad, pad, time, skyroads::rgb(0xf2f2ff), s);
        if (!delta.empty()) {
            canvas_.text(w - pad - skyroads::UiCanvas::text_width(delta, s), pad, delta, colour, s);
        }
    }
    const skyroads::UiCanvas& canvas() const { return canvas_; }

private:
    skyroads::UiCanvas canvas_;
};

} // namespace

std::size_t pack_scene_tag(int world) {
    return std::size_t(std::clamp(world, 0, skyroads::kPackWorlds - 1)) * 3u;
}

skyroads::DecodedRoadLevel pack_map_level(const skyroads::RoadDocument& road, std::size_t position) {
    skyroads::DecodedRoadLevel level;
    level.archive_index = position + 1u;
    level.config = road.config;
    level.palette = road.palette;
    level.rows = road.rows;
    return level;
}

GameSession::RoadSource GameSession::game_road(std::size_t playable) const {
    RoadSource s;
    s.number = static_cast<std::uint32_t>(playable + 1u);
    s.scene_tag = playable;
    s.world = skyroads::product_world_for_level(playable);
    s.final_road = playable + 1u == skyroads::kPlayableLevelCount;
    s.title = "Road " + std::to_string(playable + 1u);
    return s;
}

GameSession::RoadSource GameSession::pack_map(std::size_t index) const {
    const skyroads::Pack& pack = *request_.pack;
    const skyroads::PackMap& map = pack.maps.at(index);
    RoadSource s;
    s.number = static_cast<std::uint32_t>(index + 1u);
    s.world = std::size_t(std::clamp(map.look.world, 0, skyroads::kPackWorlds - 1));
    s.scene_tag = pack_scene_tag(map.look.world);
    s.level = std::make_shared<const skyroads::DecodedRoadLevel>(pack_map_level(map.road, index));
    s.final_road = index + 1u == pack.maps.size();
    s.map = map.id;
    s.title = map.name;
    const auto picture = request_.pack_pictures.find(map.id);
    if (picture != request_.pack_pictures.end()) {
        s.visuals = std::make_shared<const skyroads::GameplayVisualAssets>(
            content_.gameplay().visuals().with_world(s.world, picture->second));
    }
    return s;
}

skyroads::DecodedRoadLevel GameSession::level_of(const RoadSource& source) const {
    if (source.level) return *source.level;
    return content_.gameplay().roads().decode(
        skyroads::road_archive_index_for_playable(source.number - 1u));
}

std::optional<skyroads::GhostRun> GameSession::ghost_for(const RoadSource& source,
                                                         const skyroads::DecodedRoadLevel& level) {
    const std::string slot = source.pack() ? source.map : skyroads::road_slot(source.number);
    if (request_.ghost && skyroads::run_slot(*request_.ghost) == slot) {
        if (auto ghost = skyroads::GhostRun::make(*request_.ghost, level)) return ghost;
    }
    if (persistence_->directory().empty()) return std::nullopt;
    try {
        auto best = skyroads::RunLibrary(persistence_->directory()).best(slot, skyroads::road_digest(level));
        if (!best) {
            SDL_Log("no ghost for %s: no best run of this road version", slot.c_str());
            return std::nullopt;
        }
        const std::uint32_t ticks = best->finish_ticks;
        auto ghost = skyroads::GhostRun::make(std::move(*best), level);
        if (ghost) SDL_Log("ghost: best run of %s (%u ticks)", slot.c_str(), unsigned(ticks));
        else SDL_Log("no ghost for %s: the best run does not reproduce", slot.c_str());
        return ghost;
    } catch (const std::exception& error) {
        SDL_Log("no ghost: %s", error.what());
    }
    return std::nullopt;
}

GameSession::RoadEnd GameSession::drive_road(const RoadSource& source, bool show_level_only,
                                skyroads::ProductRunResult& result,
                                std::optional<skyroads::RunRecord>& record) {
    platform_.input().clear_edges();
    gameplay_audio_.begin_level();
    input_.set_demo_mode(false);
    skyroads::ProductRunRequest request;
    request.playable_level = source.scene_tag;
    request.show_level_only = show_level_only;
    request.adjust_jumps = true;  // sky2.c enables it globally
    request.control_device = gameplay_control_device();
    request.sound = gameplay_audio_.sound_gate();
    if (source.pack()) {
        request.road = source.level;
        request.world = source.world;
        request.final_road = source.final_road;
        request.visuals = source.visuals;
    }
    // Every real run is recorded (a demo's preview is not a run), and
    // raced against a ghost when there is one.
    skyroads::ProductTickObservers observers;
    std::optional<skyroads::RunRecorder> recorder;
    std::optional<skyroads::GhostRun> ghost;
    TickCount ticks;
    if (!show_level_only) {
        const skyroads::DecodedRoadLevel level = level_of(source);
        recorder.emplace(source.number, level, request.adjust_jumps, content_id_, source.map,
                         request.sound, request_.pack ? request_.pack->details.id : std::string());
        observers.add(&*recorder);
        ghost = ghost_for(source, level);
        if (ghost) observers.add(&*ghost);
        observers.add(&ticks);
        request.tick_observer = &observers;
    }
    skyroads::ProductRoadDriver driver(
        content_.gameplay(), request, input_, video_, gameplay_audio_);
    RunHud hud;
    auto update_hud = [&]() {
        const skyroads::Settings& e = platform_.settings();
        video_.set_ghost(ghost && e.ghost ? &*ghost : nullptr);
        if (show_level_only || !e.run_timer) {
            platform_.set_present_panel(nullptr, 0, 0);
            return;
        }
        std::optional<std::int64_t> gap;
        if (ghost && e.ghost) {
            gap = ghost->delta_ticks(ticks.count, driver.run().session().gameplay.position.x);
        }
        int width = 0;
        int height = 0;
        platform_.window_pixel_size(width, height);
        hud.draw(ticks.count, gap, height);
        platform_.set_present_panel(&hud.canvas(), (width - hud.canvas().width()) / 2,
                                    std::max(4, height / 90));
    };
    update_hud();
    driver.open();
    RoadEnd end = RoadEnd::Crashed;
    bool stopped = false;
    while (!platform_.quitting()) {
        update_hud();
        // F1 opens the settings. A finger has no Esc: its on-screen button
        // (the same action) pauses, and the settings are a row of that menu.
        const bool menu_button = platform_.input().consume_pressed(ProductAction::Overlay);
        const bool by_touch = menu_button && platform_.touch_input();
        if (menu_button && !by_touch) open_settings(platform_, settings_);
        if (platform_.input().consume_pressed(ProductAction::Back) || by_touch) {
            skyroads::MenuView menu;
            menu.set_title("PAUSED");
            menu.set_subtitle(source.title);
            enum class Item { Resume, Restart, Settings, Quit };
            const std::pair<Item, const char*> rows[] = {
                {Item::Resume, "Resume"},
                {Item::Restart, source.pack() ? "Restart map" : "Restart road"},
                {Item::Settings, "Settings"},
                {Item::Quit, source.pack() ? "Back to the pack" : "Back to roads"},
            };
            std::vector<std::string> labels;
            int settings_row = -1;  // run_menu opens the settings from it, and stays
            for (const auto& [item, label] : rows) {
                if (item == Item::Settings) settings_row = int(labels.size());
                labels.push_back(label);
            }
            menu.set_actions(std::move(labels));
            const int choice = run_menu(platform_, settings_, menu, true, settings_row);
            const Item chosen = choice < 0 ? Item::Resume : rows[choice].first;
            if (chosen == Item::Restart || chosen == Item::Quit) {
                end = chosen == Item::Restart ? RoadEnd::Restart : RoadEnd::Quit;
                stopped = true;
                driver.abort();
            }
            if (platform_.quitting()) break;
            if (stopped) break;
        }
        if (!driver.frame(false)) break;
    }
    if (platform_.quitting()) driver.abort();
    if (!stopped && !platform_.quitting()) {
        update_hud();  // the final time stays up through the finish
        driver.close();
    }
    video_.set_ghost(nullptr);
    platform_.set_present_panel(nullptr, 0, 0);
    result = driver.result();
    record.reset();
    if (recorder) {
        recorder->finish(result.game.result);
        record = recorder->record();
    }
    video_.end_level();
    platform_.input().clear_edges();
    if (stopped) return end;
    if (platform_.quitting()) return RoadEnd::Quit;
    return result.game.result.exit == skyroads::GameplaySessionExit::RoadCompleted
        ? RoadEnd::Completed : RoadEnd::Crashed;
}

int GameSession::play_roads(std::size_t road) {
    apply_effects(flow_.restore_level_select(static_cast<uint16_t>(road - 1u)));
    auto confirm = [&]() {
        skyroads::ProductTickInput in;
        in.command = skyroads::ProductFlowInput::Confirm;
        in.pressed = true;
        apply_effects(flow_.input(in, next_random()));  // road music
    };
    // The level select's cursor onto a road (Up/Down as in the menu).
    auto select_road = [&](std::size_t target) {
        for (int step = 0; step < 64 && flow_.selected_level() != target; ++step) {
            skyroads::ProductTickInput move;
            move.command = flow_.selected_level() < target ? skyroads::ProductFlowInput::Down
                                                           : skyroads::ProductFlowInput::Up;
            move.pressed = true;
            apply_effects(flow_.input(move, next_random()));
        }
    };
    confirm();
    const bool keep_records = !request_.playtest && !persistence_->directory().empty();
    while (!platform_.quitting()) {
        const std::size_t level = flow_.selected_level();
        const bool preview =
            demo_.active() && level >= static_cast<std::size_t>(demo_.full_roads);
        const RoadSource source = game_road(level);
        skyroads::ProductRunResult result;
        std::optional<skyroads::RunRecord> record;
        const RoadEnd end = drive_road(source, preview, result, record);
        if (end == RoadEnd::Restart) continue;  // music keeps playing
        const bool completed = end == RoadEnd::Completed;
        FinishRecords records;
        if (!preview && keep_records && end != RoadEnd::Quit) {
            records = keep_run(source, completed, result, record);
        }
        if (end == RoadEnd::Quit || preview) {
            if (preview) show_order_screen();
            apply_effects(flow_.finish_game(skyroads::ProductGameResult::Abort));
            break;
        }
        apply_effects(flow_.finish_game(product_game_result(result)));
        persistence_->save_config(flow_.config());
        if (!completed) continue;  // RestartPlayerLevel: same road, same song
        if (request_.playtest) break;
        if (!keep_records) record.reset();
        const ResultsChoice choice = show_results(source, result, records, record);
        // A finish moves the original's cursor on to the next road
        // (finish_game); Retry takes it back to the road just driven.
        if (choice == ResultsChoice::Retry) {
            select_road(level);
            confirm();
        } else if (choice == ResultsChoice::Next) {
            select_road(std::min<std::size_t>(level + 1u, skyroads::kPlayableLevelCount - 1u));
            confirm();
        } else {
            break;
        }
    }
    return 0;
}

int GameSession::play_pack(std::size_t first) {
    const skyroads::Pack& pack = *request_.pack;
    if (pack.maps.empty()) return 0;
    start_road_music();
    const bool keep_records = !request_.playtest && !persistence_->directory().empty();
    std::size_t index = std::min(first, pack.maps.size() - 1);
    while (!platform_.quitting()) {
        const RoadSource source = pack_map(index);
        skyroads::ProductRunResult result;
        std::optional<skyroads::RunRecord> record;
        const RoadEnd end = drive_road(source, false, result, record);
        if (end == RoadEnd::Restart) continue;
        if (end == RoadEnd::Quit) break;
        const bool completed = end == RoadEnd::Completed;
        FinishRecords records;
        if (keep_records) records = keep_run(source, completed, result, record);
        if (!completed) continue;  // a crash restarts the map
        if (request_.playtest) break;
        if (!keep_records) record.reset();
        const ResultsChoice choice = show_results(source, result, records, record);
        if (choice == ResultsChoice::Next) ++index;
        else if (choice != ResultsChoice::Retry) break;
    }
    return 0;
}

GameSession::FinishRecords GameSession::keep_run(const RoadSource& source, bool completed,
                                    const skyroads::ProductRunResult& result,
                                    const std::optional<skyroads::RunRecord>& record) {
    FinishRecords out;
    const std::filesystem::path dir = persistence_->directory();
    try {
        skyroads::RoadStats stats(dir / "stats.json");
        if (!stats.load_problem().empty()) SDL_Log("%s", stats.load_problem().c_str());
        const std::uint64_t digest = skyroads::road_digest(level_of(source));
        out.previous_best = stats.road(source.stats_key(), digest).best_ticks;
        out.new_best = stats.record(source.stats_key(), completed, result.game.session.physics_ticks, digest);
        stats.save();
    } catch (const std::exception& error) {
        SDL_Log("road stats not saved: %s", error.what());
    }
    if (record) {
        try {
            skyroads::RunLibrary runs(dir);
            runs.add_recent(*record);
            if (runs.offer_best(*record)) {
                SDL_Log("best run of %s kept (%u ticks)", skyroads::run_slot(*record).c_str(),
                        unsigned(record->finish_ticks));
            }
        } catch (const std::exception& error) {
            SDL_Log("replay not saved: %s", error.what());
        }
    }
    return out;
}

GameSession::ResultsChoice GameSession::show_results(const RoadSource& source, const skyroads::ProductRunResult& result,
                                        const FinishRecords& records,
                                        const std::optional<skyroads::RunRecord>& record) {
    const std::uint32_t ticks = result.game.session.physics_ticks;
    skyroads::MenuView menu;
    if (source.pack()) menu.set_title(source.final_road ? "PACK COMPLETED" : "MAP COMPLETED");
    else menu.set_title(source.final_road ? "THE END" : "ROAD COMPLETED");
    menu.set_subtitle(source.title);
    if (records.new_best) {
        menu.set_highlight(records.previous_best ? "New best time!" : "First finish!");
    }
    std::vector<skyroads::MenuLine> lines;
    lines.push_back({"Time", skyroads::RoadStats::format_ticks(ticks), skyroads::rgb(0x6fff9a)});
    if (records.previous_best && !records.new_best) {
        const std::uint32_t best = records.previous_best;
        const double delta = (double(ticks) - double(best)) / skyroads::kGameTicksPerSecond;
        char text[32];
        std::snprintf(text, sizeof text, "+%.2f s", delta);
        lines.push_back({"Best", skyroads::RoadStats::format_ticks(best), skyroads::rgb(0x9ea3d6)});
        lines.push_back({"Behind best", text, skyroads::rgb(0xffc24f)});
    }
    const auto& state = result.game.session.gameplay;
    lines.push_back({"Fuel left", std::to_string(state.fuel * 100u / skyroads::kMaxFuel) + "%",
                     skyroads::rgb(0xf2f2ff)});
    lines.push_back({"Oxygen left", std::to_string(state.oxygen * 100u / skyroads::kMaxOxy) + "%",
                     skyroads::rgb(0xf2f2ff)});
    menu.set_lines(std::move(lines));

    enum class Item { Retry, Next, Watch, Save, Back };
    std::vector<Item> items = {Item::Retry};
    if (!source.final_road) items.push_back(Item::Next);
    if (record) items.push_back(Item::Watch);
    if (record) items.push_back(Item::Save);
    items.push_back(Item::Back);
    bool saved = false;
    for (;;) {
        std::vector<std::string> labels;
        for (Item item : items) {
            switch (item) {
            case Item::Retry: labels.push_back("Retry"); break;
            case Item::Next: labels.push_back(source.pack() ? "Next map" : "Next road"); break;
            case Item::Watch: labels.push_back("Watch replay"); break;
            case Item::Save: labels.push_back(saved ? "Replay saved" : "Save replay"); break;
            case Item::Back: labels.push_back(source.pack() ? "Back to the pack" : "Back to roads"); break;
            }
        }
        menu.set_actions(std::move(labels));
        const int choice = run_menu(platform_, settings_, menu, false);
        if (choice < 0 || platform_.quitting()) return ResultsChoice::Back;
        switch (items[std::size_t(choice)]) {
        case Item::Retry: return ResultsChoice::Retry;
        case Item::Next: return ResultsChoice::Next;
        case Item::Back: return ResultsChoice::Back;
        case Item::Watch:
            watch_replay(*record, source);
            menu.set_cursor(std::size_t(choice));
            break;
        case Item::Save:
            if (!saved) {
                try {
                    const auto file = skyroads::RunLibrary(persistence_->directory()).save(*record);
                    SDL_Log("replay saved: %s", skyroads::path_utf8(file).c_str());
                    saved = true;
                } catch (const std::exception& error) {
                    SDL_Log("replay not saved: %s", error.what());
                }
            }
            menu.set_cursor(std::size_t(choice));
            break;
        }
    }
}

} // namespace shell
