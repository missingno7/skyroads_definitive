#include "launcher.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>
#include <utility>

#include "app_product.hpp"
#include "asset_provider.hpp"
#include "audio_output.hpp"
#include "edition.hpp"
#include "editor_session.hpp"
#include "file_io.hpp"
#include "game_content.hpp"
#include "game_session.hpp"
#include "gameplay_visual_assets.hpp"
#include "library.hpp"
#include "music_archive.hpp"
#include "original_menus.hpp"
#include "overlay_menus.hpp"
#include "pack.hpp"
#include "product_config.hpp"
#include "product_input.hpp"
#include "product_ui.hpp"
#include "replay.hpp"
#include "road_stats.hpp"
#include "run_library.hpp"
#include "settings.hpp"
#include "sfx_archive.hpp"
#include "window_ui.hpp"

namespace shell {

struct Launcher::MenuMusic {
    skyroads::SfxArchive sfx;
    skyroads::MusicArchive music;
    std::vector<std::uint8_t> intro;
    SdlAudioOutput output;
    MenuMusic(skyroads::SfxArchive s, skyroads::MusicArchive m, std::vector<std::uint8_t> i, bool enabled)
        : sfx(std::move(s)), music(std::move(m)), intro(std::move(i)), output(sfx, music, intro, enabled) {}
};

Launcher::Launcher(ProductPlatform& platform,
                   skyroads::Settings& settings,
                   skyroads::UserDataStore& store,
                   skyroads::GameLibrary& library,
                   bool audio)
    : platform_(platform), settings_(settings),
      store_(store), library_(library), audio_(audio) {}

Launcher::~Launcher() = default;

int Launcher::run() {
    refresh();
    view_.set_picture_source([this](const std::string& key) { return pictures_.get(key); });
    view_.set_library_roots([&] {
        std::vector<std::string> r;
        for (const auto& p : library_.roots()) r.push_back(skyroads::path_utf8(p));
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
        while (auto choice = platform_.take_file_choice()) {
            input = true;
            file_chosen(*choice);
        }
        // A pressed action as the page's input; false when the launcher
        // should exit.
        auto press = [&](A action, K kind) {
            if (!platform_.input().consume_pressed(action)) return true;
            input = true;
            if (view_.filter_editing() &&
                kind != K::Confirm && kind != K::Back) {
                return true;
            }
            return dispatch({kind, -1, -1});
        };
        for (const auto& [action, kind] : kCommonActions) {
            if (!press(action, kind)) return 0;
        }
        // Here Jump marks a road or map for copying, and Menu opens the
        // context menu.
        const std::pair<A, K> own[] = {{A::Back, K::Back}, {A::Jump, K::Mark}, {A::Menu, K::Context}};
        for (const auto& [action, kind] : own) {
            if (!press(action, kind)) return 0;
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
        SDL_Delay(16);
    }
}

skyroads::LauncherInput Launcher::translate(const UiEvent& e) const {
    using K = skyroads::LauncherInput::Kind;
    const ViewPlace place{density_ / canvas_scale_, 0.0f, 0.0f};
    if (std::optional<skyroads::LauncherInput> in = pointer_input(e, place)) {
        // Only the settings page holds something (a volume bar) while the
        // left button is down, and not under a finger, which drags the
        // list instead. Otherwise a held button's motion and its release
        // are the pointer moving.
        if ((in->kind == K::Drag || in->kind == K::Release) && !(settings_open_ && !e.touch)) {
            in->kind = K::Motion;
        }
        return *in;
    }
    switch (e.kind) {
    case UiEvent::Kind::Click:
    case UiEvent::Kind::Motion:
    case UiEvent::Kind::Wheel:
    case UiEvent::Kind::Scroll:
    case UiEvent::Kind::Zoom:
        break;
    case UiEvent::Kind::Release:
        // Another button let go: the pointer is there.
        return {K::Motion, place.x(e), place.y(e), {}};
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

bool Launcher::dispatch(const skyroads::LauncherInput& input) {
    if (settings_open_) {
        skyroads::LauncherInput in = input;
        if (in.kind == skyroads::LauncherInput::Kind::Settings) {
            in.kind = skyroads::LauncherInput::Kind::Back;
        }
        if (settings_input(platform_, settings_, settings_view_, in)) settings_open_ = false;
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
            const auto dest = library_.import(skyroads::path_from_utf8(command.path));
            refresh();
            view_.set_status("Added " + skyroads::path_utf8(dest.filename()));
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
        show_setting_items(platform_, settings_, settings_view_);
        return true;
    }
    return true;
}

void Launcher::launch(const std::string& id, std::size_t road,
                      std::shared_ptr<const skyroads::RunRecord> replay,
                      std::shared_ptr<const skyroads::RunRecord> ghost) {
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
        SessionRequest request;
        request.start_road = road;
        request.replay = std::move(replay);
        request.ghost = std::move(ghost);
        if (entry->pack) {
            request.pack = entry->pack_data;
            request.pack_pictures = looks_.pictures(*entry->pack_data);
        }
        run_game_session(std::move(request), audio_, platform_, settings_, target);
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

bool Launcher::edit_map(const std::string& id, std::size_t map) {
    const skyroads::LibraryEntry* entry = own_pack(id);
    if (entry == nullptr || map == 0) return true;
    platform_.set_text_input(false);
    std::size_t shown = map - 1;
    try {
        stop_menu_music();
        EditorSession editor(platform_, settings_, store_, library_, *entry, map - 1, audio_);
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

skyroads::ProductResources* Launcher::resources_for(const skyroads::LibraryEntry& entry) {
    if (!entry.provider || !entry.report.playable()) return nullptr;
    const std::string key = entry.pack ? entry.base_entry_id : entry.id;
    auto& resources = resources_[key];
    if (!resources) {
        resources = std::make_unique<skyroads::ProductResources>(
            skyroads::ProductResources::load(*entry.provider));
    }
    return resources.get();
}

std::optional<Launcher::CurrentRoad> Launcher::current_road(const std::string& id, std::size_t road) {
    const skyroads::LibraryEntry* entry = library_.find(id);
    if (entry == nullptr || road == 0) return std::nullopt;
    skyroads::ProductResources* resources = resources_for(*entry);
    if (resources == nullptr) return std::nullopt;
    if (entry->pack) {
        if (!entry->pack_data || road > entry->pack_data->maps.size()) return std::nullopt;
        const auto& map = entry->pack_data->maps[road - 1];
        return CurrentRoad{map.id, map.name, pack_map_level(map.road, road - 1)};
    }
    if (road > skyroads::kPlayableLevelCount) return std::nullopt;
    return CurrentRoad{skyroads::road_slot(static_cast<std::uint32_t>(road)), "Road " + std::to_string(road),
                       resources->roads().decode(road)};
}

void Launcher::refresh() {
    library_.scan();
    log_library();
    refresh_completion();
}

void Launcher::log_library() const {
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

void Launcher::refresh_completion() {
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

std::size_t Launcher::completion_for(const skyroads::LibraryEntry& entry) {
    try {
        ProductPersistence persistence(store_.installation_dir(entry));
        return persistence.load_config(*entry.provider).completed_level_count();
    } catch (const std::exception&) {
        return 0;
    }
}

std::vector<skyroads::LauncherRoad> Launcher::roads_for(const skyroads::LibraryEntry& entry) {
    std::vector<skyroads::LauncherRoad> roads(skyroads::kPlayableLevelCount);
    try {
        const skyroads::AssetProvider& reader = *entry.provider;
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

const std::vector<std::uint8_t>& Launcher::road_select_art_for(const skyroads::LibraryEntry& entry) {
    (void)thumbnail_for(entry);
    return road_select_art_[entry.id];
}

const std::vector<std::vector<std::uint8_t>>& Launcher::world_art_for(const skyroads::LibraryEntry& entry) {
    (void)thumbnail_for(entry);
    return world_art_[entry.id];
}

const std::vector<std::uint8_t>& Launcher::thumbnail_for(const skyroads::LibraryEntry& entry) {
    auto it = thumbnails_.find(entry.id);
    if (it != thumbnails_.end()) return it->second;
    std::vector<std::uint8_t> rgba;
    if (entry.report.playable()) {
        try {
            // The real title screen, composed from this edition's own
            // INTRO/ANIM/MAINMENU data exactly as its main menu shows it.
            const skyroads::AssetProvider& reader = *entry.provider;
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

void Launcher::update_menu_music() {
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

void Launcher::start_menu_music(const std::string& id) {
    const skyroads::LibraryEntry* entry = library_.find(id);
    if (entry == nullptr || !entry->provider) return;
    try {
        const skyroads::AssetProvider& reader = *entry->provider;
        menu_music_ = std::make_unique<MenuMusic>(
            ProductContent::load_sfx(reader),
            skyroads::MusicArchive::parse(reader.read_required("MUZAX.LZS")),
            ProductContent::load_intro_sample(reader), audio_);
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

void Launcher::stop_menu_music() {
    menu_music_.reset();
    menu_music_key_.clear();
}

void Launcher::draw(double t) {
    int w = 0;
    int h = 0;
    platform_.window_pixel_size(w, h);
    density_ = platform_.window_pixel_density();
    const WindowCanvas size = window_canvas(w, h, 320, 200);
    canvas_scale_ = size.scale;
    const int cw = size.width;
    const int ch = size.height;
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
        const skyroads::UiRect area{(canvas_.width() - pw) / 2, (canvas_.height() - ph) / 2, pw, ph};
        settings_view_.set_touch(platform_.touch_input(),
                                 int(platform_.touch_target_points() * density_ / canvas_scale_));
        settings_view_.draw(canvas_, area, t, false);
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

bool Launcher::update_road_preview(std::size_t road, double t) {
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
            const auto level = pack_map_level(map.road, road - 1);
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

} // namespace shell
