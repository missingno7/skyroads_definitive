// The game library launcher.
#pragma once

#include "editor_session.hpp"
#include "trash.hpp"

namespace shell {

class Launcher {
public:
    Launcher(const ProductOptions& options,
             ProductPlatform& platform,
             skyroads::Settings& settings,
             SessionHooks& hooks,
             skyroads::UserDataStore& store,
             skyroads::GameLibrary& library)
        : options_(options), platform_(platform), settings_(settings),
          hooks_(hooks), store_(store), library_(library) {}

    int run() {
        refresh();
        view_.set_picture_source([this](const std::string& key) { return pictures_.get(key); });
        view_.set_library_roots([&] {
            std::vector<std::string> r;
            for (const auto& p : library_.roots()) r.push_back(p.string());
            return r;
        }());
        const std::uint64_t start = SDL_GetTicksNS();
        platform_.set_ui_capture(true);
        std::uint64_t last_input = start;
        std::uint64_t next_draw = start;
        while (true) {
            platform_.pump_events();
            if (platform_.quitting()) return 0;
            bool input = false;
            for (const auto& event : platform_.take_ui_events()) {
                input = true;
                if (!dispatch(translate(event))) return 0;
            }
            using A = skyroads::ProductAction;
            using K = skyroads::LauncherInput::Kind;
            const std::pair<A, K> semantic[] = {
                {A::Up, K::Up}, {A::Down, K::Down}, {A::Left, K::Left},
                {A::Right, K::Right}, {A::Confirm, K::Confirm},
                {A::Back, K::Back}, {A::Jump, K::Mark}, {A::Menu, K::Context}};
            while (auto choice = platform_.take_file_choice()) {
                input = true;
                file_chosen(*choice);
            }
            for (const auto& [action, kind] : semantic) {
                if (platform_.input().consume_pressed(action)) {
                    input = true;
                    if (view_.filter_editing() &&
                        kind != K::Confirm && kind != K::Back) {
                        continue;
                    }
                    if (!dispatch({kind, -1, -1})) return 0;
                }
            }
            // Start (gamepad) / F1 opens the settings, as S does.
            if (platform_.input().consume_pressed(A::Overlay) && !view_.filter_editing()) {
                input = true;
                if (!dispatch({K::Settings, -1, -1})) return 0;
            }
            update_menu_music();
            // The page is drawn in software: at full rate only while a 3D
            // preview plays or just after input; otherwise 30 times a second
            // (the cursor's pulse), 10 after half a minute untouched.
            const std::uint64_t now = SDL_GetTicksNS();
            if (input) last_input = now;
            const std::uint64_t idle = now - last_input;
            const std::uint64_t interval =
                preview_shown_ || idle < UINT64_C(500000000) ? 0
                : idle < UINT64_C(30000000000)              ? UINT64_C(1000000000) / 30
                                                            : UINT64_C(1000000000) / 10;
            if (now < next_draw) {
                SDL_Delay(8);
                continue;
            }
            next_draw = now + interval;
            draw((now - start) / 1e9);
            if (!options_.capture_frame.empty() && platform_.capture_written()) {
                // The platform has captured the presented framebuffer
                // (canvas plus any GPU preview), after --capture-after.
                return 0;
            }
            SDL_Delay(16);
        }
    }

private:
    skyroads::LauncherInput translate(const UiEvent& e) const {
        using K = skyroads::LauncherInput::Kind;
        const float d = canvas_scale_;
        switch (e.kind) {
        case UiEvent::Kind::Click: {
            skyroads::LauncherInput in{e.code == SDL_BUTTON_RIGHT ? K::Context
                                       : e.clicks >= 2 ? K::DoubleClick : K::Click,
                                       e.x * density_ / d, e.y * density_ / d, {}};
            in.touch = e.touch;
            return in;
        }
        case UiEvent::Kind::Scroll: {
            skyroads::LauncherInput in{K::Scroll, e.x * density_ / d, e.y * density_ / d, {}};
            in.touch = true;
            return in;
        }
        case UiEvent::Kind::Zoom:
            break;
        case UiEvent::Kind::Release:
        case UiEvent::Kind::Motion:
            // The settings page holds a volume bar while the left button is
            // down (a finger drags the list instead).
            if (settings_open_ && !e.touch) {
                if (e.kind == UiEvent::Kind::Release && e.code == SDL_BUTTON_LEFT) {
                    return {K::Release, e.x * density_ / d, e.y * density_ / d, {}};
                }
                if (e.kind == UiEvent::Kind::Motion && e.code == 1) {
                    return {K::Drag, e.x * density_ / d, e.y * density_ / d, {}};
                }
            }
            return {K::Motion, e.x * density_ / d, e.y * density_ / d, {}};
        case UiEvent::Kind::Wheel:
            return {K::Wheel, 0, e.y, {}};
        case UiEvent::Kind::Text:
            return {K::Text, 0, 0, e.text};
        case UiEvent::Kind::DropFile:
            return {K::Drop, 0, 0, e.text};
        case UiEvent::Kind::Key:
            switch (e.code) {
            case SDL_SCANCODE_APPLICATION: return {K::Context, -1, -1, {}};  // the Menu key
            case SDL_SCANCODE_F5: return {K::Refresh};
            case SDL_SCANCODE_TAB: return {K::CycleSort};
            case SDL_SCANCODE_SLASH:
            case SDL_SCANCODE_F3: return {K::ToggleFilterEditing};
            case SDL_SCANCODE_BACKSPACE: return {K::Backspace};
            case SDL_SCANCODE_PAGEUP: return {K::PageUp};
            case SDL_SCANCODE_PAGEDOWN: return {K::PageDown};
            case SDL_SCANCODE_HOME: return {K::Home};
            case SDL_SCANCODE_END: return {K::End};
            case SDL_SCANCODE_E:
                return view_.filter_editing() ? skyroads::LauncherInput{K::Motion, -1, -1, {}}
                                              : skyroads::LauncherInput{K::Editor};
            case SDL_SCANCODE_S:
            case SDL_SCANCODE_F1:
                return view_.filter_editing() ? skyroads::LauncherInput{K::Motion, -1, -1, {}}
                                              : skyroads::LauncherInput{K::Settings};
            case SDL_SCANCODE_R:
            case SDL_SCANCODE_N:
            case SDL_SCANCODE_C:
            case SDL_SCANCODE_M:
            case SDL_SCANCODE_P:
            case SDL_SCANCODE_DELETE: {
                if (view_.filter_editing()) return {K::Motion, -1, -1, {}};
                switch (e.code) {
                case SDL_SCANCODE_R: return {K::Watch};
                case SDL_SCANCODE_N: return {K::NewMap};
                case SDL_SCANCODE_C: return {K::CopyIn};
                case SDL_SCANCODE_M: return {K::MapMenu};
                case SDL_SCANCODE_P: return {K::PackMenu};
                default: return {K::Delete};
                }
            }
            default: break;
            }
            break;
        }
        return {K::Motion, -1, -1, {}};
    }

    // Returns false when the launcher should exit.
    bool dispatch(const skyroads::LauncherInput& input) {
        if (settings_open_) {
            skyroads::LauncherInput in = input;
            if (in.kind == skyroads::LauncherInput::Kind::Settings) {
                in.kind = skyroads::LauncherInput::Kind::Back;
            }
            const skyroads::SettingsResult r = settings_view_.handle(in);
            if (r.changed >= 0) {
                platform_.apply_setting(settings_view_.items()[std::size_t(r.changed)]);
                settings_view_.set_items(skyroads::make_setting_items(settings_, platform_.display_refresh_hz()));
            }
            if (r.close) settings_open_ = false;
            return true;
        }
        const bool was_editing = view_.filter_editing();
        const skyroads::LauncherCommand command = view_.handle(input);
        if (was_editing != view_.filter_editing()) {
            platform_.set_text_input(view_.filter_editing());
        }
        using C = skyroads::LauncherCommand::Kind;
        switch (command.kind) {
        case C::None: return true;
        case C::Quit: return false;
        case C::Refresh:
            refresh();
            view_.set_status("Library updated");
            return true;
        case C::Import:
            try {
                const auto dest = library_.import(command.path);
                refresh();
                view_.set_status("Added " + dest.filename().string());
            } catch (const std::exception& error) {
                SDL_Log("import of %s failed: %s", command.path.c_str(), error.what());
                view_.set_status("That file couldn't be added.");
            }
            return true;
        case C::Edit:
            return edit_map(command.id, command.road);
        case C::NewPack:
            try {
                const std::string id = create_pack(command.text, nullptr);
                reopen(id, 0);
                view_.set_status(platform_.touch_input() ? "Your pack is ready" : "N adds a map, C copies maps in");
            } catch (const std::exception& error) {
                SDL_Log("new pack failed: %s", error.what());
                view_.set_status("The pack couldn't be made.");
            }
            platform_.set_text_input(false);
            return true;
        case C::CopyMaps:
            try {
                copy_maps(command);
            } catch (const std::exception& error) {
                SDL_Log("copy failed: %s", error.what());
                view_.set_status("Those maps couldn't be copied.");
            }
            platform_.set_text_input(false);
            return !platform_.quitting();
        case C::Pack:
            try {
                pack_action(command);
            } catch (const std::exception& error) {
                SDL_Log("pack change failed: %s", error.what());
                view_.set_status(error.what());
            }
            platform_.set_text_input(false);
            return !platform_.quitting();
        case C::Launch:
            launch(command.id, command.road);
            return !platform_.quitting();
        case C::Watch:
            if (auto run = run_to_watch(command.id, command.road)) {
                launch(command.id, 0, std::make_shared<const skyroads::RunRecord>(std::move(*run)));
            } else {
                view_.set_status("No run to watch yet.");
            }
            return !platform_.quitting();
        case C::Runs:
            show_runs(command.id, command.road);
            return true;
        case C::Run:
            run_action(command);
            return !platform_.quitting();
        case C::Settings:
            settings_open_ = true;
            settings_view_.set_title("SETTINGS");
            settings_view_.set_footer("Arrows or click to change   Esc Back");
            settings_view_.set_items(skyroads::make_setting_items(settings_, platform_.display_refresh_hz()));
            return true;
        }
        return true;
    }

    // ---------------------------------------------------------------- packs

    // Slots (game roads "ROAD07", pack maps "M0003") with a recorded run.
    std::set<std::string> slots_with_runs(const skyroads::LibraryEntry& entry) {
        std::set<std::string> slots;
        std::error_code ec;
        const auto dir = store_.installation_dir(entry) / "replays";
        for (const char* folder : {"best", "recent"}) {
            for (const auto& f : std::filesystem::directory_iterator(dir / folder, ec)) {
                const std::string name = f.path().filename().string();
                const auto dash = name.find('-');
                if (dash != std::string::npos) slots.insert(name.substr(0, dash));
            }
        }
        return slots;
    }

    // A road (1-based) or pack map as it is now: its run slot, title and
    // decoded road.
    struct CurrentRoad {
        std::string slot;
        std::string title;
        skyroads::DecodedRoadLevel level;
    };
    std::optional<CurrentRoad> current_road(const std::string& id, std::size_t road) {
        const skyroads::LibraryEntry* entry = library_.find(id);
        if (entry == nullptr || road == 0) return std::nullopt;
        skyroads::ProductResources* resources = resources_for(*entry);
        if (resources == nullptr) return std::nullopt;
        if (entry->pack) {
            if (!entry->pack_data || road > entry->pack_data->maps.size()) return std::nullopt;
            const auto& map = entry->pack_data->maps[road - 1];
            return CurrentRoad{map.id, map.name, decoded(map.road, road)};
        }
        if (road > skyroads::kPlayableLevelCount) return std::nullopt;
        return CurrentRoad{skyroads::road_slot(static_cast<std::uint32_t>(road)), "Road " + std::to_string(road),
                           resources->roads().decode(road)};
    }

    // The run Watch plays for a road (1-based) or pack map: its best, else
    // the newest that still plays on it.
    std::optional<skyroads::RunRecord> run_to_watch(const std::string& id, std::size_t road) {
        const skyroads::LibraryEntry* entry = library_.find(id);
        const auto current = current_road(id, road);
        if (entry == nullptr || !current) return std::nullopt;
        return skyroads::RunLibrary(store_.installation_dir(*entry)).showcase(current->slot, current->level);
    }

    // ------------------------------------------------------------- replays

    static std::string run_outcome(const skyroads::RunRecord& run) {
        const std::uint32_t steps = static_cast<std::uint32_t>(run.ticks.size());
        if (run.completed()) return skyroads::RoadStats::format_ticks(run.finish_ticks);
        if (run.exit == skyroads::RunExit::Crashed) return "Crashed " + skyroads::RoadStats::format_ticks(steps);
        return "Stopped " + skyroads::RoadStats::format_ticks(steps);
    }

    // "1 Dec 21:59"; the year only when it is not this year's.
    static std::string run_date(std::int64_t seconds) {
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

    // The replay browser of a road or map; `cursor` reselects a row.
    void show_runs(const std::string& id, std::size_t road, std::size_t cursor = 0) {
        const skyroads::LibraryEntry* entry = library_.find(id);
        const auto current = current_road(id, road);
        if (entry == nullptr || !current) return;
        const std::uint64_t digest = skyroads::road_digest(current->level);
        std::vector<skyroads::LauncherRun> list;
        for (const auto& f : skyroads::RunLibrary(store_.installation_dir(*entry)).list(current->slot)) {
            skyroads::LauncherRun r;
            r.path = f.path.u8string();
            r.watchable = f.run.road_digest == digest;
            r.saved = f.kind == skyroads::RunFile::Kind::Saved;
            r.name = f.name;
            r.detail = run_outcome(f.run);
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

    // Watch, keep, rename or delete one stored run, then back to the list.
    void run_action(const skyroads::LauncherCommand& command) {
        const skyroads::LibraryEntry* entry = library_.find(command.id);
        if (entry == nullptr) return;
        skyroads::RunLibrary runs(store_.installation_dir(*entry));
        const std::filesystem::path file = std::filesystem::u8path(command.path);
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
                    view_.set_status("That replay couldn't be read.");
                }
                break;
            case skyroads::RunAction::Race:
                if (auto run = skyroads::load_run(file)) {
                    launch(command.id, command.road, nullptr,
                           std::make_shared<const skyroads::RunRecord>(std::move(*run)));
                } else {
                    view_.set_status("That replay couldn't be read.");
                }
                break;
            case skyroads::RunAction::Keep:
                if (auto run = skyroads::load_run(file)) {
                    const auto kept = runs.save(*run);
                    view_.set_status("Kept as " + kept.stem().u8string());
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

    std::string game_title(const std::string& edition) const {
        for (const auto& e : library_.entries()) {
            if (!e.pack && e.report.profile && e.report.profile->id == edition) {
                return e.subtitle;  // "Xmas Special, English, 1993"
            }
        }
        return edition;
    }

    const skyroads::LibraryEntry* own_pack(const std::string& id) const {
        const skyroads::LibraryEntry* e = library_.find(id);
        return e && e->own_pack() ? e : nullptr;
    }

    // Shared art of a playable entry (a pack uses its base game's).
    skyroads::ProductResources* resources_for(const skyroads::LibraryEntry& entry) {
        if (!entry.provider || !entry.report.playable()) return nullptr;
        const std::string key = entry.pack ? entry.base_entry_id : entry.id;
        auto& resources = resources_[key];
        if (!resources) {
            skyroads::ProviderAssetReader reader(entry.provider);
            resources = std::make_unique<skyroads::ProductResources>(skyroads::ProductResources::load(reader));
        }
        return resources.get();
    }

    static skyroads::DecodedRoadLevel decoded(const skyroads::RoadDocument& road, std::size_t index) {
        skyroads::DecodedRoadLevel level;
        level.archive_index = index;
        level.config = road.config;
        level.palette = road.palette;
        level.rows = road.rows;
        return level;
    }

    // A pack's card picture: its title image, else its first map's world.
    std::vector<std::uint8_t> pack_thumbnail(const skyroads::LibraryEntry& entry) {
        const skyroads::Pack& pack = *entry.pack_data;
        if (const auto* png = pack.title_image()) {
            try {
                return skyroads::resize_cover(skyroads::decode_png(*png), 320, 200).pixels;
            } catch (const std::exception& error) {
                SDL_Log("title image of %s: %s", pack.details.name.c_str(), error.what());
            }
        }
        if (pack.maps.empty()) return {};
        try {
            skyroads::ProductResources* res = resources_for(entry);
            if (res == nullptr) return {};
            const skyroads::PackMap& first = pack.maps.front();
            const std::size_t world = std::size_t(std::clamp(first.look.world, 0, skyroads::kPackWorlds - 1));
            const auto art = looks_.visuals(res->visuals(), pack, first);
            const skyroads::GameplayVisualAssets& v = art ? *art : res->visuals();
            return skyroads::indexed_to_rgba(v.base_frame(world), v.palette(first.road.palette, world));
        } catch (const std::exception& error) {
            SDL_Log("pack picture of %s: %s", pack.details.name.c_str(), error.what());
            return {};
        }
    }

    skyroads::LauncherCard pack_card(const skyroads::LibraryEntry& e) {
        skyroads::LauncherCard c;
        c.id = e.id;
        c.title = e.title;
        c.subtitle = e.subtitle;
        c.source = e.source_label();
        c.pack = true;
        c.own_pack = e.own_pack();
        c.deletable = pack_deletable(e);
        c.playable = e.report.playable() && e.provider != nullptr;
        if (!e.pack_data) return c;
        const skyroads::Pack& pack = *e.pack_data;
        c.author = pack.details.author;
        c.description = pack.details.description;
        c.base_note = e.base_note;
        c.roads = pack.maps.size();
        skyroads::RoadStats stats;
        std::set<std::string> runs;
        if (c.playable) {
            stats = skyroads::RoadStats(store_.installation_dir(e) / "stats.json");
            if (!stats.load_problem().empty()) SDL_Log("%s", stats.load_problem().c_str());
            runs = slots_with_runs(e);
        }
        c.edition = pack.details.base_edition;
        std::size_t index = 0;
        for (const auto& m : pack.maps) {
            skyroads::LauncherMap lm;
            lm.id = m.id;
            lm.name = m.name;
            lm.section = m.section;
            lm.world = m.look.world;
            lm.game = m.look.game == pack.details.base_edition ? std::string() : m.look.game;
            lm.own_picture = !m.look.image.empty();
            if (lm.own_picture) {
                lm.look_label = "Own picture";
            } else {
                lm.look_label = "World " + std::to_string(m.look.world + 1);
                if (!lm.game.empty()) lm.look_label += " of " + game_title(lm.game);
                if (c.playable) lm.look_note = looks_.note(pack, m);
            }
            // As the map is now: a record of an earlier version does not count.
            const skyroads::RoadRecord& r = stats.road(m.id, skyroads::road_digest(decoded(m.road, index++)));
            lm.stats.attempts = r.attempts;
            lm.stats.completions = r.completions;
            lm.stats.best_ticks = r.best_ticks;
            lm.stats.ghost = runs.count(m.id) > 0;
            c.completed += r.completions ? 1u : 0u;
            c.maps.push_back(std::move(lm));
        }
        auto it = thumbnails_.find(e.id);
        if (it == thumbnails_.end()) it = thumbnails_.emplace(e.id, pack_thumbnail(e)).first;
        c.thumbnail = it->second;
        return c;
    }

    // Reloads the library after a change and shows the pack on `map`.
    void reopen(const std::string& id, std::size_t map) {
        thumbnails_.erase(id);
        preview_key_.clear();
        refresh();
        view_.select_id(id);
        view_.open_page(map);
    }

    // Makes a new pack of yours playing on `base` (a game entry).
    std::string create_pack(const std::string& name, const skyroads::LibraryEntry* base) {
        const std::string title = name.empty() ? "My pack" : name;
        skyroads::Pack pack = skyroads::Pack::create(title);
        if (base == nullptr) {
            for (const auto& e : library_.entries()) {
                if (!e.pack && e.report.playable() && e.report.profile) {
                    if (base == nullptr || e.report.profile->id == "classic-en") base = &e;
                }
            }
        }
        if (base != nullptr && base->report.profile) pack.details.base_edition = base->report.profile->id;
        std::filesystem::create_directories(library_.user_packs_root());
        pack.save(skyroads::unused_pack_folder(library_.user_packs_root(), title));
        return pack.details.id;
    }

    // The roads of a game or the maps of a pack, ready to go into a pack.
    std::vector<skyroads::PackMap> maps_from(const skyroads::LibraryEntry& source,
                                             const std::vector<std::size_t>& roads) {
        std::vector<skyroads::PackMap> out;
        if (source.pack) {
            for (std::size_t r : roads) {
                if (r >= 1 && r <= source.pack_data->maps.size()) out.push_back(source.pack_data->maps[r - 1]);
            }
            return out;
        }
        const auto all = skyroads::decode_roads_archive(source.provider->read_required("ROADS.LZS"));
        for (std::size_t r : roads) {
            if (r < 1 || r >= all.size() || !all[r].present) continue;
            skyroads::PackMap m;
            m.name = "Road " + std::to_string(r);
            m.look.world = int((r - 1) / 3);
            if (source.report.profile) m.look.game = source.report.profile->id;
            m.road = all[r];
            out.push_back(std::move(m));
        }
        return out;
    }

    void copy_maps(const skyroads::LauncherCommand& command) {
        const skyroads::LibraryEntry* source = library_.find(command.id);
        if (source == nullptr || (!source->pack && !source->provider)) return;
        std::string target = command.path;
        if (target.empty()) target = create_pack(command.text, source->pack ? library_.find(source->base_entry_id) : source);
        refresh();
        const skyroads::LibraryEntry* dest = own_pack(target);
        if (dest == nullptr) throw std::runtime_error("that pack can't be changed");
        skyroads::Pack pack = skyroads::Pack::load(dest->pack_folder);
        const std::size_t first = pack.maps.size();
        for (auto& m : maps_from(*source, command.roads)) {
            if (m.look.game == pack.details.base_edition) m.look.game.clear();
            // An own picture travels with the map.
            const std::vector<std::uint8_t>* picture = nullptr;
            if (!m.look.image.empty() && source->pack_data) {
                const auto pic = source->pack_data->files.find(m.look.image);
                if (pic != source->pack_data->files.end()) picture = &pic->second;
            }
            m.look.image.clear();
            const std::size_t at = pack.add_map(std::move(m.road), m.name, m.look);
            pack.maps[at].definitive_only = m.definitive_only;
            if (picture) pack.set_map_picture(at, *picture);
        }
        const std::size_t added = pack.maps.size() - first;
        if (added == 0) return;
        pack.save(dest->pack_folder);
        reopen(target, first + 1);
        view_.set_status(added == 1 ? "Copied to " + pack.details.name
                                    : "Copied " + std::to_string(added) + " maps to " + pack.details.name);
        // One road copied: straight into the editor on the copy.
        if (added == 1 && !source->pack) edit_map(target, first + 1);
    }

    bool edit_map(const std::string& id, std::size_t map) {
        const skyroads::LibraryEntry* entry = own_pack(id);
        if (entry == nullptr || map == 0) return true;
        platform_.set_text_input(false);
        std::size_t shown = map - 1;
        try {
            stop_menu_music();
            EditorSession editor(options_, platform_, settings_, hooks_, store_, library_, *entry, map - 1);
            const bool keep_running = editor.run();
            shown = editor.current_map();
            if (!keep_running) return false;
        } catch (const std::exception& error) {
            SDL_Log("editor failed to open: %s", error.what());
            view_.set_status("The editor couldn't open this map.");
        }
        platform_.set_window_title("SkyRoads Definitive");
        platform_.set_ui_capture(true);
        reopen(id, shown + 1);
        return true;
    }

    void pack_action(const skyroads::LauncherCommand& command) {
        using A = skyroads::PackAction;
        const skyroads::LibraryEntry* entry = library_.find(command.id);
        if (entry == nullptr || !entry->pack_data) return;
        if (command.action == A::ExportZip) {
            platform_.ask_save_file("zip:" + entry->id, "ZIP archive", "zip", entry->title + ".zip");
            return;
        }
        if (command.action == A::EditCopy) {
            skyroads::Pack copy = *entry->pack_data;
            copy.details.id = skyroads::new_pack_id();
            std::filesystem::create_directories(library_.user_packs_root());
            copy.save(skyroads::unused_pack_folder(library_.user_packs_root(), copy.details.name));
            reopen(copy.details.id, 1);
            view_.set_status("This copy is yours to edit");
            return;
        }
        if (command.action == A::DeletePack) {
            // Its folder or ZIP, to the Recycle Bin (Windows) or deleted.
            if (!pack_deletable(*entry)) return;
            const std::filesystem::path path = entry->own_pack() ? entry->pack_folder : entry->source;
            const std::string title = entry->title;
            if (const std::string problem = move_to_trash(path); !problem.empty()) {
                view_.set_status(title + " was not deleted: " + problem);
                return;
            }
            refresh();
            view_.set_status(kDeletesToTrash ? title + " is in the Recycle Bin" : title + " deleted");
            return;
        }
        if (!entry->own_pack()) return;
        const std::filesystem::path folder = entry->pack_folder;
        skyroads::Pack pack = skyroads::Pack::load(folder);
        const std::size_t i = command.road ? command.road - 1 : 0;
        const bool has_map = command.road >= 1 && command.road <= pack.maps.size();
        std::size_t show = command.road;
        switch (command.action) {
        case A::NewMap: {
            skyroads::PackLook look;
            if (has_map) look = pack.maps[i].look;
            const std::size_t at = pack.add_map(skyroads::EditorDocument().road(),
                                                "Map " + std::to_string(pack.maps.size() + 1), look,
                                                has_map ? i + 1 : pack.maps.size());
            pack.save(folder);
            reopen(entry->id, at + 1);
            edit_map(command.id, at + 1);
            return;
        }
        case A::RenameMap:
            if (!has_map || command.text.empty()) return;
            pack.maps[i].name = command.text;
            pack.maps[i].road.name = command.text;
            break;
        case A::DuplicateMap:
            if (!has_map) return;
            show = pack.duplicate_map(i) + 1;
            break;
        case A::MoveUp:
            if (!has_map || i == 0) return;
            pack.move_map(i, i - 1);
            show = i;
            break;
        case A::MoveDown:
            if (!has_map || i + 1 >= pack.maps.size()) return;
            pack.move_map(i, i + 1);
            show = i + 2;
            break;
        case A::RemoveMap:
            if (!has_map) return;
            pack.remove_map(i);
            show = std::min(command.road, pack.maps.size());
            break;
        case A::SetSection:
            if (!has_map) return;
            pack.maps[i].section = command.text;
            break;
        case A::SetWorld:
            if (!has_map) return;
            pack.clear_map_picture(i);
            pack.maps[i].look.world = std::clamp(command.value, 0, skyroads::kPackWorlds - 1);
            pack.maps[i].look.game = command.text == pack.details.base_edition ? std::string() : command.text;
            break;
        case A::ChoosePicture:
            if (!has_map) return;
            platform_.ask_open_file("bg:" + entry->id + ":" + pack.maps[i].id, "PNG picture", "png");
            return;
        case A::SetName:
            if (command.text.empty()) return;
            pack.details.name = command.text;
            break;
        case A::SetAuthor: pack.details.author = command.text; break;
        case A::SetDescription: pack.details.description = command.text; break;
        case A::ChooseTitleImage:
            platform_.ask_open_file("title:" + entry->id, "PNG picture", "png");
            return;
        case A::ClearTitleImage: pack.files.erase(skyroads::kPackTitleImage); break;
        case A::ExportDos: {
            const auto base = library_.find(entry->base_entry_id);
            if (base == nullptr) throw std::runtime_error("the base game is missing");
            const auto problems = pack.dos_export_problems(base->provider->read_required("ROADS.LZS"));
            if (!problems.empty()) {
                view_.set_status("Not for DOS: " + problems.front());
                return;
            }
            platform_.ask_save_file("dos:" + entry->id, "SkyRoads roads", "lzs", "ROADS.LZS");
            return;
        }
        case A::DeletePack:
        case A::ExportZip:
        case A::EditCopy: return;
        }
        pack.save(folder);
        if (i == 0) thumbnails_.erase(entry->id);
        reopen(entry->id, show);
    }

    // Whether a pack's own folder or ZIP holds only it, so deleting that
    // deletes the pack and nothing else: one of your packs, or a pack added
    // to the library as its own folder or ZIP (not one inside a game's
    // folder or a ZIP with other things in it).
    bool pack_deletable(const skyroads::LibraryEntry& e) const {
        if (!e.pack) return false;
        if (e.own_pack()) return true;
        std::error_code ec;
        if (e.source.empty() || !std::filesystem::exists(e.source, ec)) return false;
        if (skyroads::looks_like_distribution(e.source)) return false;
        for (const auto& other : library_.entries()) {
            if (&other != &e && other.source == e.source) return false;
        }
        if (std::filesystem::is_directory(e.source, ec)) {
            return e.zip_prefix.empty() && std::filesystem::exists(e.source / skyroads::kPackManifestName, ec);
        }
        return true;  // a ZIP of its own
    }

    // A file chosen in a native dialog (title image, exports).
    void file_chosen(const ProductPlatform::FileChoice& choice) {
        if (choice.path.empty()) return;  // cancelled
        const auto colon = choice.tag.find(':');
        const std::string what = choice.tag.substr(0, colon);
        std::string id = choice.tag.substr(colon + 1);
        std::string map_id;
        if (const auto second = id.find(':'); second != std::string::npos) {
            map_id = id.substr(second + 1);
            id.resize(second);
        }
        const skyroads::LibraryEntry* entry = library_.find(id);
        if (entry == nullptr || !entry->pack_data) return;
        try {
            if (what == "title" && entry->own_pack()) {
                std::ifstream in(std::filesystem::u8path(choice.path), std::ios::binary);
                std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
                (void)skyroads::decode_png(bytes);  // must be a picture we can show
                skyroads::Pack pack = skyroads::Pack::load(entry->pack_folder);
                pack.files[skyroads::kPackTitleImage] = std::move(bytes);
                pack.save(entry->pack_folder);
                reopen(id, 0);
                view_.set_status("Title image set");
            } else if (what == "bg" && entry->own_pack()) {
                std::ifstream in(std::filesystem::u8path(choice.path), std::ios::binary);
                std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
                (void)skyroads::world_from_image(skyroads::decode_png(bytes));  // must work as a background
                skyroads::Pack pack = skyroads::Pack::load(entry->pack_folder);
                std::size_t index = pack.maps.size();
                for (std::size_t k = 0; k < pack.maps.size(); ++k) {
                    if (pack.maps[k].id == map_id) index = k;
                }
                if (index == pack.maps.size()) return;
                pack.set_map_picture(index, std::move(bytes));
                pack.save(entry->pack_folder);
                reopen(id, index + 1);
                view_.set_status("Background set");
            } else if (what == "zip") {
                std::filesystem::path out = std::filesystem::u8path(choice.path);
                if (out.extension().empty()) out += ".zip";
                entry->pack_data->export_zip(out);
                view_.set_status("Exported " + out.filename().u8string());
            } else if (what == "dos") {
                const auto base = library_.find(entry->base_entry_id);
                if (base == nullptr) return;
                const auto bytes = entry->pack_data->dos_roads_archive(base->provider->read_required("ROADS.LZS"));
                skyroads::write_file_atomic(std::filesystem::u8path(choice.path), bytes);
                view_.set_status("Saved ROADS.LZS for the original game");
            }
        } catch (const std::exception& error) {
            SDL_Log("%s for %s failed: %s", what.c_str(), entry->title.c_str(), error.what());
            view_.set_status(what == "title" || what == "bg" ? "That picture couldn't be used."
                                                             : "That couldn't be saved.");
        }
    }

    // The selected game's menu song while its road select or a pack's map
    // list is open, as in the original level select (a pack plays its base
    // game's). It stops on the library grid and while a game runs.
    struct MenuMusic {
        skyroads::SfxArchive sfx;
        skyroads::MusicArchive music;
        std::vector<std::uint8_t> intro;
        SdlAudioOutput output;
        MenuMusic(skyroads::SfxArchive s, skyroads::MusicArchive m, std::vector<std::uint8_t> i, bool enabled)
            : sfx(std::move(s)), music(std::move(m)), intro(std::move(i)), output(sfx, music, intro, enabled) {}
    };

    void update_menu_music() {
        std::string want;
        const skyroads::LauncherCard* card = view_.selected();
        if (card != nullptr && card->playable && (view_.on_game_page() || view_.on_pack_page())) {
            if (const skyroads::LibraryEntry* e = library_.find(card->id)) {
                want = e->pack ? e->base_entry_id : e->id;
            }
        }
        if (want != menu_music_key_) {
            stop_menu_music();
            menu_music_key_ = want;
            if (!want.empty()) start_menu_music(want);
        }
        if (menu_music_) menu_music_->output.apply_settings(settings_);
    }

    void start_menu_music(const std::string& id) {
        const skyroads::LibraryEntry* entry = library_.find(id);
        if (entry == nullptr || !entry->provider) return;
        try {
            skyroads::ProviderAssetReader reader(entry->provider);
            menu_music_ = std::make_unique<MenuMusic>(
                ProductContent::load_sfx(reader),
                skyroads::MusicArchive::parse(reader.read_required("MUZAX.LZS")),
                ProductContent::load_intro_sample(reader), !options_.no_audio);
            menu_music_->output.apply_settings(settings_);
            menu_music_->output.start();
            menu_music_->output.start_song(
                skyroads::edition_music_layout(entry->report.profile, menu_music_->music.song_count())
                    .menu_song);
        } catch (const std::exception& error) {
            menu_music_.reset();
            SDL_Log("no menu music for %s: %s", entry->title.c_str(), error.what());
        }
    }

    // A game session or the editor opens its own audio device.
    void stop_menu_music() {
        menu_music_.reset();
        menu_music_key_.clear();
    }

    void launch(const std::string& id, std::size_t road = 0,
                std::shared_ptr<const skyroads::RunRecord> replay = nullptr,
                std::shared_ptr<const skyroads::RunRecord> ghost = nullptr) {
        const skyroads::LibraryEntry* entry = library_.find(id);
        if (entry == nullptr || !entry->report.playable()) return;
        stop_menu_music();
        platform_.set_ui_capture(false);
        platform_.set_text_input(false);
        try {
            LaunchTarget target{entry->provider,
                                store_.installation_dir(*entry),
                                entry->title, entry->report.profile,
                                entry->report.content_id};
            ProductOptions options = options_;
            options.start_road = road;
            options.replay = std::move(replay);
            options.ghost = std::move(ghost);
            if (entry->pack) {
                options.pack = entry->pack_data;
                options.pack_pictures = looks_.pictures(*entry->pack_data);
                if (options.start_road == 0 && options.replay == nullptr) options.start_road = 1;
            }
            run_game_session(options, platform_, settings_, hooks_, target);
            preview_key_.clear();
            view_.set_status({});
        } catch (const std::exception& error) {
            SDL_Log("game failed to start: %s", error.what());
            view_.set_status("The game couldn't be started.");
        }
        platform_.set_window_title("SkyRoads Definitive");
        for (std::size_t a = 0;
             a < static_cast<std::size_t>(skyroads::ProductAction::Count); ++a) {
            (void)platform_.input().consume_pressed(
                static_cast<skyroads::ProductAction>(a));
        }
        platform_.set_ui_capture(true);
        refresh_completion();
    }

    std::size_t completion_for(const skyroads::LibraryEntry& entry) {
        try {
            skyroads::ProviderAssetReader reader(entry.provider);
            ProductPersistence persistence(store_.installation_dir(entry));
            return persistence.load_config(reader).completed_level_count();
        } catch (const std::exception&) {
            return 0;
        }
    }

    std::vector<skyroads::LauncherRoad> roads_for(const skyroads::LibraryEntry& entry) {
        std::vector<skyroads::LauncherRoad> roads(skyroads::kPlayableLevelCount);
        try {
            skyroads::ProviderAssetReader reader(entry.provider);
            const auto archive = skyroads::RoadsArchive::parse(reader.read_required("ROADS.LZS"));
            const std::filesystem::path dir = store_.installation_dir(entry);
            ProductPersistence persistence(dir);
            const skyroads::ProductConfig config = persistence.load_config(reader);
            const skyroads::RoadStats stats(dir / "stats.json");
            if (!stats.load_problem().empty()) SDL_Log("%s", stats.load_problem().c_str());
            const std::set<std::string> runs = slots_with_runs(entry);
            for (std::size_t i = 0; i < roads.size(); ++i) {
                roads[i].present = archive.present(i + 1);
                roads[i].finished = config.road_completed[i];
                roads[i].attempts = stats.road(i).attempts;
                roads[i].completions = stats.road(i).completions;
                roads[i].best_ticks = stats.road(i).best_ticks;
                roads[i].ghost = runs.count(skyroads::road_slot(static_cast<std::uint32_t>(i + 1))) > 0;
            }
            if (entry.report.profile && entry.report.profile->demo.active()) {
                for (std::size_t i = std::size_t(entry.report.profile->demo.preview_roads);
                     i < roads.size(); ++i) {
                    roads[i].present = false;
                }
            }
        } catch (const std::exception&) {
        }
        return roads;
    }

    const std::vector<std::uint8_t>& road_select_art_for(const skyroads::LibraryEntry& entry) {
        (void)thumbnail_for(entry);
        return road_select_art_[entry.id];
    }

    const std::vector<std::vector<std::uint8_t>>& world_art_for(const skyroads::LibraryEntry& entry) {
        (void)thumbnail_for(entry);
        return world_art_[entry.id];
    }

    const std::vector<std::uint8_t>& thumbnail_for(const skyroads::LibraryEntry& entry) {
        auto it = thumbnails_.find(entry.id);
        if (it != thumbnails_.end()) return it->second;
        std::vector<std::uint8_t> rgba;
        if (entry.report.playable()) {
            try {
                // The real title screen, composed from this edition's own
                // INTRO/ANIM/MAINMENU data exactly as its main menu shows it.
                skyroads::ProviderAssetReader reader(entry.provider);
                const auto* profile = entry.report.profile;
                ProductContent content = ProductContent::load(
                    reader, profile != nullptr && profile->prerelease_demo);
                const skyroads::ProductUiSurface surface =
                    make_main_menu_surface(content.ui(), content.animation(), 0);
                rgba = skyroads::indexed_to_rgba(surface.pixels, surface.palette);
                // Its episode backgrounds, for the road grid's thumbnails.
                auto& worlds = world_art_[entry.id];
                worlds.clear();
                for (std::size_t w = 0; w < skyroads::kGameplayWorldCount; ++w) {
                    worlds.push_back(
                        BackgroundPictures::to_rgba(content.gameplay().visuals().world(w)).pixels);
                }
                // And its road-select background (world names).
                if (!content.ui().level_select.empty()) {
                    skyroads::ProductUiSurface roads;
                    skyroads::product_ui_draw_archive(
                        roads, content.ui().level_select[0], 0, false);
                    road_select_art_[entry.id] =
                        skyroads::indexed_to_rgba(roads.pixels, roads.palette);
                }
            } catch (const std::exception& error) {
                SDL_Log("thumbnail for %s failed: %s", entry.title.c_str(), error.what());
                rgba.clear();
            }
        }
        return thumbnails_.emplace(entry.id, std::move(rgba)).first->second;
    }

    void refresh() {
        library_.scan();
        log_library();
        refresh_completion();
    }

    // Identification details are for developers and bug reports, not for
    // the launcher: they go to the log.
    void log_library() const {
        for (const auto& e : library_.entries()) {
            SDL_Log("library: %s | %s | %s | %s | profile=%s | %s",
                    e.id.substr(0, 12).c_str(), e.title.c_str(), e.subtitle.c_str(),
                    e.source_label().c_str(),
                    e.report.profile ? e.report.profile->id.c_str() : "-",
                    skyroads::to_string(e.report.compatibility));
            if (e.report.profile) {
                for (const auto& l : e.report.profile->limitations) SDL_Log("  limitation: %s", l.c_str());
            }
            for (const auto& n : e.report.notes) SDL_Log("  note: %s", n.c_str());
            for (const auto& m : e.report.missing) SDL_Log("  missing: %s", m.c_str());
        }
    }

    void refresh_completion() {
        std::vector<skyroads::LauncherCard> cards;
        for (const auto& e : library_.entries()) {
            if (e.pack) {
                cards.push_back(pack_card(e));
                continue;
            }
            skyroads::LauncherCard c;
            c.id = e.id;
            c.title = e.title;
            c.subtitle = e.subtitle;
            c.source = e.source_label();
            c.compatibility = skyroads::to_string(e.report.compatibility);
            c.playable = e.report.playable() && e.provider != nullptr;
            if (e.report.profile) c.edition = e.report.profile->id;
            c.roads = e.report.road_count;
            if (e.report.profile) {
                c.language = e.report.profile->language;
                c.year = e.report.profile->year;
            }
            if (c.playable) {
                c.completed = completion_for(e);
                c.thumbnail = thumbnail_for(e);
                c.road_select_art = road_select_art_for(e);
                c.world_art = world_art_for(e);
                c.road_list = roads_for(e);
            }
            cards.push_back(std::move(c));
        }
        view_.set_cards(std::move(cards));
    }

    void draw(double t) {
        int w = 0;
        int h = 0;
        platform_.window_pixel_size(w, h);
        density_ = platform_.window_pixel_density();
        // Keep the software canvas cost bounded on 4K displays.
        canvas_scale_ = w > 2400 ? 2.0f : 1.0f;
        const int cw = std::max(320, int(w / canvas_scale_));
        const int ch = std::max(200, int(h / canvas_scale_));
        if (canvas_.width() != cw || canvas_.height() != ch) canvas_.resize(cw, ch);
        // After a finger: touch-sized buttons with plain names (no keys).
        view_.set_touch(platform_.touch_input(),
                        int(platform_.touch_target_points() * density_ / canvas_scale_));
        view_.draw(canvas_, t);
        if (const skyroads::UiRect f = view_.text_field(); f.w > 0 && f != text_area_) {
            text_area_ = f;
            const float k = canvas_scale_ / density_;  // canvas pixels -> window points
            platform_.set_text_input_area(int(f.x * k), int(f.y * k), int(f.w * k), int(f.h * k));
        }
        std::size_t preview_road = 0;
        skyroads::UiRect preview_rect{};
        // The 3D preview is composited over the canvas, so it pauses while a
        // menu or prompt is open on top of the page.
        const bool preview = !settings_open_ && !view_.modal_open() &&
                             view_.road_preview(preview_road, preview_rect) &&
                             update_road_preview(preview_road, t);
        preview_shown_ = preview;
        if (settings_open_) {
            const int pw = std::min(canvas_.width() - 20, std::max(480, canvas_.width() * 60 / 100));
            const int ph = std::min(canvas_.height() - 20, std::max(400, canvas_.height() * 82 / 100));
            settings_area_ = {(canvas_.width() - pw) / 2, (canvas_.height() - ph) / 2, pw, ph};
            settings_view_.set_touch(platform_.touch_input(),
                                     int(platform_.touch_target_points() * density_ / canvas_scale_));
            settings_view_.draw(canvas_, settings_area_, t, false);
        }
        if (preview && preview_.replaying()) {
            preview_.present_replay(platform_, canvas_, preview_rect, t - preview_started_);
        } else if (preview) {
            // No run yet: slow fly-through from the start of the road, looping.
            const double row = std::fmod((t - preview_started_) * 4.0,
                                         std::max<double>(1.0, double(preview_.rows())));
            preview_.present(platform_, canvas_, preview_rect, row, 3.5);
        } else {
            platform_.present_canvas(canvas_.pixels(), canvas_.width(), canvas_.height(), canvas_.version());
        }
    }

    bool update_road_preview(std::size_t road, double t) {
        const skyroads::LauncherCard* card = view_.selected();
        if (card == nullptr) return false;
        const std::string key = card->id + "#" + std::to_string(road);
        if (key == preview_key_) return preview_.ready();
        preview_key_ = key;
        preview_started_ = t;
        try {
            const skyroads::LibraryEntry* entry = library_.find(card->id);
            if (entry == nullptr) return false;
            skyroads::ProductResources* resources = resources_for(*entry);
            if (resources == nullptr) return false;
            if (entry->pack) {
                if (!entry->pack_data || road < 1 || road > entry->pack_data->maps.size()) return false;
                const skyroads::PackMap& map = entry->pack_data->maps[road - 1];
                const auto level = decoded(map.road, road);
                preview_.set_level(*resources, pack_scene_tag(map.look.world), level,
                                   looks_.visuals(resources->visuals(), *entry->pack_data, map));
                preview_.set_replay(skyroads::RunLibrary(store_.installation_dir(*entry)).showcase(map.id, level));
                return true;
            }
            const auto level = resources->roads().decode(road);
            preview_.set_level(*resources, road - 1, level);
            // The best run of this road, else the newest one.
            preview_.set_replay(skyroads::RunLibrary(store_.installation_dir(*entry))
                                    .showcase(skyroads::road_slot(static_cast<std::uint32_t>(road)), level));
            return true;
        } catch (const std::exception& error) {
            SDL_Log("road preview unavailable: %s", error.what());
            preview_ = RoadPreview{};
            return false;
        }
    }


    const ProductOptions& options_;
    ProductPlatform& platform_;
    skyroads::Settings& settings_;
    SessionHooks& hooks_;
    skyroads::UserDataStore& store_;
    skyroads::GameLibrary& library_;
    skyroads::LibraryView view_;
    skyroads::SettingsView settings_view_;
    bool preview_shown_ = false;  // a live 3D preview was on the last frame
    bool settings_open_ = false;
    skyroads::UiRect settings_area_{};
    skyroads::UiCanvas canvas_;
    std::unordered_map<std::string, std::vector<std::uint8_t>> thumbnails_;
    std::unordered_map<std::string, std::vector<std::uint8_t>> road_select_art_;
    std::unordered_map<std::string, std::vector<std::vector<std::uint8_t>>> world_art_;
    std::unordered_map<std::string, std::unique_ptr<skyroads::ProductResources>> resources_;
    RoadPreview preview_;
    LookResolver looks_{library_};
    BackgroundPictures pictures_{library_};
    std::string preview_key_;
    std::unique_ptr<MenuMusic> menu_music_;
    std::string menu_music_key_;  // entry whose menu song plays
    double preview_started_ = 0.0;
    float density_ = 1.0f;
    skyroads::UiRect text_area_{};  // the text field last given to the keyboard
    float canvas_scale_ = 1.0f;
};

} // namespace shell
