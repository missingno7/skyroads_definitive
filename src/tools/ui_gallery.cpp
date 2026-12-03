// skyroads-ui-gallery: draws every screen of the interface (launcher pages
// and dialogs, settings, pause and results menus, the replay bar, the
// editor) at common window sizes and on two phones (the touch layouts),
// sized as the shell sizes them. Each screen is written as a PPM, and every
// text that did not fit (shortened with an ellipsis, or off the canvas) is
// listed.
//
//   skyroads-ui-gallery [--out DIR] [--game DIR] [--check]
//
// --game adds the editor on road 1 of that distribution. --check exits 1
// when any text did not fit (the CTest gate).
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "editor_view.hpp"
#include "library_view.hpp"
#include "menu_view.hpp"
#include "replay_bar.hpp"
#include "settings.hpp"
#include "settings_menu.hpp"
#include "settings_view.hpp"

using namespace skyroads;
namespace fs = std::filesystem;

namespace {

struct Window {
    const char* name;
    int w, h;
    int touch = 0;  // a phone: the 48 dp touch target in pixels (0: mouse and keys)
};

// Windows the interface has to work in. The launcher and the editor draw a
// half-size canvas above 2400 pixels wide (launcher.hpp, editor_session.hpp).
// The phones: 720p at two pixels a dp, 1080p at 2.625.
const Window kWindows[] = {
    {"1280x720", 1280, 720},   {"1280x800", 1280, 800},   {"1366x768", 1366, 768},
    {"1920x1080", 1920, 1080}, {"2560x1440", 2560, 1440}, {"3440x1440", 3440, 1440},
    {"3840x2160", 3840, 2160}, {"phone-1280x720", 1280, 720, 96}, {"phone-2400x1080", 2400, 1080, 126},
};

int canvas_divisor(int window_w) { return window_w > 2400 ? 2 : 1; }

struct Gallery {
    fs::path out;
    bool write = true;
    // problem text -> screens it appears on
    std::map<std::string, std::set<std::string>> problems;
    int screens = 0;

    void save(const std::string& name, UiCanvas& cv) {
        ++screens;
        for (const std::string& p : cv.take_text_problems()) problems[p].insert(name);
        if (!write) return;
        std::ofstream file(out / (name + ".ppm"), std::ios::binary);
        file << "P6\n" << cv.width() << ' ' << cv.height() << "\n255\n";
        const auto& px = cv.pixels();
        for (std::size_t i = 0; i < px.size(); i += 4) file.write(reinterpret_cast<const char*>(&px[i]), 3);
    }
};

std::vector<LauncherRoad> roads(std::size_t n) {
    std::vector<LauncherRoad> r(n);
    for (std::size_t i = 0; i < n; ++i) {
        r[i].finished = i < 12 ? 3 : 0;
        r[i].attempts = 40 + std::uint32_t(i);
        r[i].completions = i < 12 ? 7 : 0;
        r[i].best_ticks = i < 12 ? 1234 + std::uint32_t(i) * 97 : 0;
        r[i].ghost = i < 12;
    }
    return r;
}

LauncherCard game(const std::string& id, const std::string& title, const std::string& subtitle,
                  const std::string& language, int year, const std::string& edition) {
    LauncherCard c;
    c.id = id;
    c.title = title;
    c.subtitle = subtitle;
    c.source = "C:\\Users\\player\\AppData\\Roaming\\SkyRoadsDefinitive\\SkyRoads\\games\\" + id;
    c.compatibility = Compatibility::Known;
    c.language = language;
    c.year = year;
    c.edition = edition;
    c.roads = 30;
    c.completed = 12;
    c.road_list = roads(30);
    return c;
}

LauncherCard pack(const std::string& id, const std::string& title, std::size_t maps) {
    LauncherCard c;
    c.id = id;
    c.pack = true;
    c.own_pack = true;
    c.title = title;
    c.subtitle = std::to_string(maps) + (maps == 1 ? " map" : " maps") + " by Player One";
    c.author = "Player One";
    c.description = "Twelve short roads over the original worlds, from gentle to mean.";
    c.edition = "classic-en";
    c.roads = maps;
    for (std::size_t i = 0; i < maps; ++i) {
        LauncherMap m;
        m.id = "M" + std::to_string(1000 + i);
        m.name = i == 2 ? "The long way round the burning sun" : "Map " + std::to_string(i + 1);
        m.section = i == 0 ? "Warm-up" : i == 4 ? "The hard ones" : "";
        m.world = int(i % 10);
        m.look_label = i == 3 ? "World 4 of SkyRoads Xmas Special" : "World " + std::to_string(i % 10 + 1);
        m.stats = roads(1)[0];
        c.maps.push_back(m);
    }
    return c;
}

std::vector<LauncherCard> library() {
    return {
        game("classic-en-1993", "SkyRoads", "Original release, English, 1993", "en", 1993, "classic-en-1993"),
        game("classic-en", "SkyRoads", "Full release, English, 1994", "en", 1994, "classic-en"),
        game("classic-de", "SkyRoads", "Full release, German, 1994", "de", 1994, "classic-de"),
        game("classic-fr", "SkyRoads", "Full release, French, 1994", "fr", 1994, "classic-fr"),
        game("demo-de", "SkyRoads", "Shareware demo, German, 1994", "de", 1994, "demo-de"),
        game("sony-en", "SkyRoads", "Sony bundle demo, English, 1994", "en", 1994, "sony-en"),
        game("xmas-en", "SkyRoads Xmas Special", "Xmas Special, English, 1993", "en", 1993, "xmas-en"),
        game("xmas-de", "SkyRoads Xmas Special", "Xmas Special, German, 1993", "de", 1993, "xmas-de"),
        pack("pack-a", "Sunday drives", 12),
        pack("pack-b", "msngno", 2),
    };
}

std::vector<LauncherRun> runs() {
    std::vector<LauncherRun> r;
    auto add = [&](std::string label, std::string detail, bool saved, bool watchable) {
        LauncherRun run;
        run.label = std::move(label);
        run.detail = std::move(detail);
        run.path = "replays/x.srrun";
        run.name = saved ? run.label : "";
        run.saved = saved;
        run.watchable = watchable;
        r.push_back(run);
    };
    add("Best time (1 Dec 21:59)", "0:10.72", false, true);
    add("Best of an older version", "0:11.05", false, false);
    add("My cleanest run so far, no jumps", "0:10.98", true, true);
    add("2 Dec 09:14", "Crashed 0:04.31", false, true);
    add("1 Dec 22:10", "Finished 0:11.40", false, true);
    add("1 Dec 22:05 (older version)", "Stopped 0:02.12", false, false);
    return r;
}

void library_screens(Gallery& g, const Window& win) {
    using K = LauncherInput::Kind;
    const int d = canvas_divisor(win.w);
    UiCanvas cv;
    cv.resize(win.w / d, win.h / d);
    const std::string at = std::string(win.name);
    const std::vector<std::string> roots{"D:\\Games\\SkyRoads\\games",
                                         "C:\\Users\\player\\AppData\\Roaming\\SkyRoadsDefinitive\\SkyRoads\\games"};
    auto view_of = [&](std::vector<LauncherCard> cards) {
        LibraryView v;
        v.set_cards(std::move(cards));
        v.set_library_roots(roots);
        v.set_touch(win.touch > 0, win.touch / d);
        // No pictures: the background chooser shows its tiles plain.
        v.set_picture_source([](const PictureKey&) { return PictureRef{}; });
        return v;
    };
    auto view_with = [&]() { return view_of(library()); };
    auto shot = [&](LibraryView& v, const std::string& name) {
        cv.clear(rgb(0));
        v.draw(cv, 1.0);
        v.draw(cv, 1.0);  // menus lay out on the first draw
        (void)cv.take_text_problems();
        cv.clear(rgb(0));
        v.draw(cv, 1.0);
        g.save(at + "-" + name, cv);
    };
    {
        LibraryView v = view_with();
        v.set_status("Imported SkyRoads Xmas Special (German, 1993).");
        shot(v, "launcher-grid");
        v.handle(LauncherInput::keyed(K::Context));
        shot(v, "launcher-card-menu");
        v.handle(LauncherInput(K::Back));
        v.handle(LauncherInput(K::Back));
        shot(v, "launcher-quit");
    }
    {
        LibraryView v = view_with();
        v.select_id("classic-en");
        v.open_page(7);
        shot(v, "launcher-game-page");
        v.handle(LauncherInput::keyed(K::Context));
        shot(v, "launcher-road-menu");
    }
    {
        LibraryView v = view_with();
        v.select_id("classic-en");
        v.open_page(7);
        v.show_runs("classic-en", 7, "Replays: Road 7", runs());
        shot(v, "launcher-replays");
        v.handle(LauncherInput(K::Confirm));
        shot(v, "launcher-replay-menu");
        v.handle(LauncherInput(K::Down));
        v.handle(LauncherInput(K::Down));
        v.handle(LauncherInput(K::Down));
        v.handle(LauncherInput(K::Confirm));
        shot(v, "launcher-replay-delete");
    }
    {
        LibraryView v = view_with();
        v.select_id("pack-a");
        v.open_page(3);
        shot(v, "launcher-pack-page");
        v.handle(LauncherInput(K::MapMenu));
        shot(v, "launcher-map-menu");
    }
    {
        LibraryView v = view_with();
        v.select_id("pack-a");
        v.open_page(1);
        v.handle(LauncherInput(K::PackMenu));
        shot(v, "launcher-pack-menu");
    }
    {
        LibraryView v = view_with();
        v.select_id("classic-en");
        v.open_page(4);
        v.handle(LauncherInput(K::Mark));
        v.handle(LauncherInput(K::Right));
        v.handle(LauncherInput(K::Mark));
        v.handle(LauncherInput::keyed(K::Context));
        shot(v, "launcher-marked-menu");
        v.handle(LauncherInput(K::Back));
        v.handle(LauncherInput(K::Editor));
        shot(v, "launcher-copy-roads");
    }
    {
        // Nothing in the library yet.
        LibraryView v = view_of({});
        shot(v, "launcher-empty");
    }
    {
        // The unusual cards: an unknown version, a game with files missing,
        // a pack without a game to play it with, somebody else's pack.
        std::vector<LauncherCard> cards = library();
        cards[1].compatibility = Compatibility::Compatible;
        cards[2].compatibility = Compatibility::Incomplete;
        cards[2].playable = false;
        cards[9].playable = false;
        cards[9].description.clear();
        cards[8].own_pack = false;
        cards[8].description.clear();
        cards[8].base_note = "Made for SkyRoads Xmas Special; playing with your SkyRoads";
        LibraryView v = view_of(cards);
        v.select_id("classic-en");
        shot(v, "launcher-grid-unknown");
        v.select_id("classic-de");
        shot(v, "launcher-grid-incomplete");
        v.select_id("pack-b");
        shot(v, "launcher-grid-needs-game");
        v.select_id("pack-a");
        shot(v, "launcher-grid-shared");
        v.open_page(2);
        shot(v, "launcher-shared-page");
        v.handle(LauncherInput(K::Editor));
        shot(v, "launcher-shared-edit");
    }
    {
        // A new pack: no maps; then choosing where to copy maps from.
        std::vector<LauncherCard> cards = library();
        cards.push_back(pack("pack-c", "Empty pack", 0));
        cards.back().description.clear();
        LibraryView v = view_of(cards);
        v.select_id("pack-c");
        v.open_page(0);
        shot(v, "launcher-pack-empty");
        v.handle(LauncherInput(K::CopyIn));
        shot(v, "launcher-copy-into");
    }
    {
        // The map menu's dialogs: delete, the background chooser.
        LibraryView v = view_with();
        v.select_id("pack-a");
        v.open_page(3);
        v.handle(LauncherInput(K::Delete));
        v.handle(LauncherInput(K::Confirm));
        shot(v, "launcher-map-delete");
        v.handle(LauncherInput(K::Back));
        v.handle(LauncherInput(K::MapMenu));
        for (int k = 0; k < 5; ++k) v.handle(LauncherInput(K::Down));  // Background...
        v.handle(LauncherInput(K::Confirm));
        shot(v, "launcher-background");
    }
    {
        // A prompt, with a name the font shows letter by letter.
        LibraryView v = view_with();
        v.handle(LauncherInput(K::End));
        v.handle(LauncherInput(K::Confirm));
        v.handle(LauncherInput(K::Text, 0, 0, "\xC5\xBDlu\xC5\xA5ou\xC4\x8Dk\xC3\xBD k\xC5\xAF\xC5\x88, gr\xC3\xB6\xC3\x9F" "er"));
        shot(v, "launcher-prompt");
    }
}

void settings_screens(Gallery& g, const Window& win) {
    // Volumes part way, so the bars show lit and unlit segments.
    Settings shown = default_settings();
    shown.music_volume = 60;
    shown.sound_volume = 30;
    // The rows that wait for another setting: the Faithful mode, muted.
    Settings waiting = shown;
    waiting.presentation = ProductPresentationMode::FaithfulIndexed;
    waiting.run_timer = false;
    waiting.muted = true;
    // Each screen with the cursor on every row in turn (its help line); the
    // picture is the first row's.
    auto shots = [&](UiCanvas& cv, UiRect area, bool compact, int target, const Settings& s, const std::string& name) {
        SettingsView v;
        v.set_items(make_setting_items(s, 165.0));
        v.set_touch(win.touch > 0, target);
        for (std::size_t row = v.items().size(); row-- > 0;) {
            v.handle(LauncherInput(LauncherInput::Kind::Up));
            cv.clear(rgb(compact ? 0 : 0x05061a));
            v.draw(cv, area, 1.0, compact);
            if (row > 0) {
                for (const std::string& p : cv.take_text_problems()) g.problems[p].insert(name);
            }
        }
        g.save(name, cv);
    };
    // In the launcher: a page on the half-size canvas (launcher.hpp).
    {
        const int d = canvas_divisor(win.w);
        UiCanvas cv;
        cv.resize(win.w / d, win.h / d);
        const int pw = std::min(cv.width() - 20, std::max(480, cv.width() * 60 / 100));
        const int ph = std::min(cv.height() - 20, std::max(400, cv.height() * 82 / 100));
        const UiRect area{(cv.width() - pw) / 2, (cv.height() - ph) / 2, pw, ph};
        shots(cv, area, false, win.touch / d, shown, std::string(win.name) + "-settings-launcher");
        shots(cv, area, false, win.touch / d, waiting, std::string(win.name) + "-settings-waiting");
    }
    // Over a road: a panel in window pixels (src/shell/overlay_menus.cpp, run_settings_panel).
    {
        const int pw = std::clamp(win.w * 62 / 100, std::min(win.w, 520), win.w);
        const int ph = std::clamp(win.h * 64 / 100, std::min(win.h, 400), win.h);
        UiCanvas cv;
        cv.resize(pw, ph);
        shots(cv, {0, 0, pw, ph}, true, win.touch, shown, std::string(win.name) + "-settings-panel");
    }
}

void menu_screens(Gallery& g, const Window& win) {
    // src/shell/overlay_menus.cpp, run_menu: the panel size and scale.
    const int pw = std::clamp(win.w * 42 / 100, std::min(win.w, 420), win.w);
    const int scale = std::max(1, pw / 260);
    auto shot = [&](MenuView& m, const std::string& name) {
        m.set_touch(win.touch > 0, win.touch);
        const int ph = std::min(win.h, m.preferred_height(scale, pw));
        UiCanvas cv;
        cv.resize(pw, ph);
        cv.clear(rgb(0));
        m.draw(cv, {0, 0, pw, ph}, 1.0);
        m.draw(cv, {0, 0, pw, ph}, 1.0);
        (void)cv.take_text_problems();
        cv.clear(rgb(0));
        m.draw(cv, {0, 0, pw, ph}, 1.0);
        g.save(std::string(win.name) + "-" + name, cv);
    };
    {
        MenuView m;
        m.set_title("PAUSED");
        m.set_subtitle("Sunday drives: The long way round the burning sun");
        m.set_actions({"Resume", "Restart map", "Settings", "Quit to the pack"});
        shot(m, "menu-pause");
    }
    {
        MenuView m;
        m.set_title("ROAD COMPLETED");
        m.set_subtitle("Road 17");
        m.set_lines({{"Time", "0:42.31", rgb(0x6fff9a)},
                     {"Best", "0:40.02", rgb(0x9ea3d6)},
                     {"Behind best", "+2.29 s", rgb(0xffc24f)},
                     {"Fuel left", "37%", rgb(0xf2f2ff)},
                     {"Oxygen left", "81%", rgb(0xf2f2ff)}});
        m.set_actions({"Retry", "Next road", "Watch replay", "Save replay", "Back to roads"});
        shot(m, "menu-results");
        m.set_title("PACK COMPLETED");
        m.set_highlight("New best time!");
        m.set_actions({"Retry", "Watch replay", "Replay saved", "Back to the pack"});
        shot(m, "menu-results-best");
    }
    {
        MenuView m;
        m.set_title("UNSAVED CHANGES");
        m.set_subtitle("Sunday drives");
        m.set_actions({"Save", "Discard", "Cancel"});
        shot(m, "menu-unsaved");
    }
}

void replay_screens(Gallery& g, const Window& win) {
    // src/shell/game_session_replay.cpp, watch_replay: the bar's width and height.
    const int margin = std::max(8, win.h / 60);
    const int bar_scale = ReplayBar::scale_for(win.h);
    ReplayBar sizing;
    sizing.set_touch(win.touch > 0, win.touch);
    const int bw = std::min(win.w - 2 * margin, std::max(win.w * 7 / 10, sizing.min_width(bar_scale)));
    const int bh = sizing.height_for(bar_scale);
    ReplayBarState st;
    st.title = "Sunday drives: The long way round the burning sun";
    st.seconds = 12.34;
    st.length = 61.5;
    st.speed = "0.25x";
    st.outcome = "Finished 1:01.50";
    for (int ended = 0; ended < 2; ++ended) {
        st.ended = ended != 0;
        st.paused = st.ended;
        UiCanvas cv;
        cv.resize(bw, bh);
        ReplayBar bar;
        bar.set_touch(win.touch > 0, win.touch);
        bar.draw(cv, {0, 0, bw, bh}, st, bar_scale);
        g.save(std::string(win.name) + (ended ? "-replay-bar-end" : "-replay-bar"), cv);
    }
}

void editor_screens(Gallery& g, const Window& win, const std::string& game) {
    if (game.empty()) return;
    const int d = canvas_divisor(win.w);
    const int w = win.w / d;
    const int h = win.h / d;
    EditorView view(EditorDocument::import_from_archive(game + "/ROADS.LZS", 1));
    UiCanvas cv;
    cv.resize(w, h);
    view.set_touch(win.touch > 0, win.touch / d);
    view.layout(w, h);
    view.set_background_label("own picture");
    view.set_map_neighbours(true, true);
    auto shot = [&](const std::string& name, double t = 1.0) {
        view.draw(cv, t);
        (void)cv.take_text_problems();
        view.draw(cv, t);
        g.save(std::string(win.name) + "-" + name, cv);
    };
    using Key = EditorInput::Key;
    shot("editor");
    // The largest brush in words, and every colour (Advanced).
    view.set_brush(CellBrush::word(0x05CA));
    view.set_palette_advanced(true);
    view.select_palette_entry(24);
    view.set_cursor({20, 2});
    if (win.touch) {
        view.set_panel(EditorView::Panel::Level);
        shot("editor-map");
        view.set_panel(EditorView::Panel::Colours);
        shot("editor-colours");
        view.set_panel(EditorView::Panel::Brush);
    } else {
        shot("editor-advanced");
    }
    // The 3D view (the shell draws the road into it), then its status.
    view.handle(EditorInput::key_press(Key::F7));
    shot("editor-3d");
    view.handle(EditorInput::key_press(Key::F7));
    // The question before rows with something on them are cut off.
    view.request_rows(10);
    shot("editor-shorten");
    view.handle(EditorInput::key_press(Key::Escape));
    // A status and a problem with a long text.
    view.document().set_gravity(30);
    view.document().set_cell(3, 3, 0);
    view.handle(EditorInput::character('c', false, true));
    shot("editor-status", 2.0);
}

} // namespace

int main(int argc, char** argv) {
    Gallery g;
    g.out = "ui-gallery";
    std::string game;
    bool check = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--out" && i + 1 < argc) g.out = argv[++i];
        else if (a == "--game" && i + 1 < argc) game = argv[++i];
        else if (a == "--check") check = true;
        else {
            std::cerr << "usage: skyroads-ui-gallery [--out DIR] [--game DIR] [--check]\n";
            return 2;
        }
    }
    try {
        g.write = !check;
        if (g.write) fs::create_directories(g.out);
        for (const Window& win : kWindows) {
            library_screens(g, win);
            settings_screens(g, win);
            menu_screens(g, win);
            replay_screens(g, win);
            editor_screens(g, win, game);
        }
    } catch (const std::exception& error) {
        std::cerr << "skyroads-ui-gallery: " << error.what() << '\n';
        return 1;
    }
    for (const auto& [text, where] : g.problems) {
        std::cout << text << "\n   on";
        int n = 0;
        for (const std::string& s : where) {
            if (n++ == 6) {
                std::cout << " ... (" << where.size() << " screens)";
                break;
            }
            std::cout << ' ' << s;
        }
        std::cout << '\n';
    }
    std::cout << (g.problems.empty() ? "PASS" : "FAIL") << " ui-gallery screens=" << g.screens
              << " problems=" << g.problems.size() << '\n';
    return check && !g.problems.empty() ? 1 : 0;
}
