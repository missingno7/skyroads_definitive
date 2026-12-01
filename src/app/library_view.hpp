// Game library browser: the top-level SkyRoads Definitive interface.
// Pure presentation/interaction model; the SDL shell feeds it input and
// presents its canvas.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "ui_canvas.hpp"

namespace skyroads {

struct LauncherRoad {
    bool present = true;
    std::uint32_t finished = 0;     // original SKYROADS.CFG counter
    std::uint32_t attempts = 0;
    std::uint32_t completions = 0;
    std::uint32_t best_ticks = 0;   // 0 = none
    bool ghost = false;             // a best-run ghost is recorded
};

struct LauncherCard {
    std::string id;
    std::string title;
    std::string subtitle;      // edition · language · year
    std::string source;
    std::string compatibility; // verified/known/compatible/incomplete
    std::string language;
    int year = 0;
    std::size_t roads = 0;
    std::size_t completed = 0;
    bool campaign = false;
    bool playable = true;
    std::vector<std::uint8_t> thumbnail;  // RGBA 320x200, may be empty
    std::vector<LauncherRoad> road_list;  // 30 entries when known
    // RGBA 320x200 of the edition's own road-select background (GOMENU):
    // world names and thumbnails are cropped from it.
    std::vector<std::uint8_t> road_select_art;
};

struct LauncherInput {
    enum class Kind {
        Up, Down, Left, Right, Confirm, Back, PageUp, PageDown, Home, End,
        Refresh, CycleSort, ToggleFilterEditing, Backspace, Text,
        Click, DoubleClick, Wheel, Motion, Drop, Editor, Settings, Watch,
    } kind;
    float x = 0, y = 0;  // canvas pixels for pointer events; wheel delta in y
    std::string text;

    LauncherInput(Kind k, float px = 0, float py = 0, std::string t = {})
        : kind(k), x(px), y(py), text(std::move(t)) {}
};

struct LauncherCommand {
    enum class Kind { None, Launch, Edit, Quit, Refresh, Import, Settings, Watch } kind = Kind::None;
    std::string id;    // entry id for Launch/Edit
    std::string path;  // for Import
    std::size_t road = 0;  // Launch: 0 = original intro flow, else road 1..30; Watch: road

    LauncherCommand() = default;
    LauncherCommand(Kind k, std::string entry = {}, std::string file = {}, std::size_t road_index = 0)
        : kind(k), id(std::move(entry)), path(std::move(file)), road(road_index) {}
};

class LibraryView {
public:
    enum class Sort { Title, Year, Language, Completion };

    void set_cards(std::vector<LauncherCard> cards);
    void set_status(std::string status) { status_ = std::move(status); }
    void set_library_roots(std::vector<std::string> roots) { roots_ = std::move(roots); }
    void select_id(const std::string& id);

    LauncherCommand handle(const LauncherInput& input);
    void draw(UiCanvas& canvas, double time_seconds);

    const LauncherCard* selected() const;
    bool filter_editing() const { return filter_editing_; }
    bool on_game_page() const { return page_ == Page::Game; }
    // When a road is selected on the game page: its 1-based number and the
    // canvas rectangle the shell should fill with a live 3D preview.
    bool road_preview(std::size_t& road, UiRect& rect) const;
    void open_game_page();
    // Whether the selected road has a run to watch (shown in the footer).
    void set_watch_available(bool available) { watch_available_ = available; }

private:
    enum class Page { Grid, Game };
    LauncherCommand handle_game_page(const LauncherInput& input);
    void draw_game_page(UiCanvas& canvas, double time_seconds);
    int road_hit(float x, float y) const;

    Page page_ = Page::Grid;
    bool watch_available_ = false;
    int road_cursor_ = 0;            // 0 = play from intro, 1..30 roads
    int hover_road_ = -1;
    UiRect preview_rect_{};
    std::vector<UiRect> road_rects_; // 0..30, last drawn
    void rebuild_visible();
    void layout(int width, int height);
    void ensure_visible();
    int hit_test(float x, float y) const;

    std::vector<LauncherCard> cards_;
    std::vector<std::size_t> visible_;
    std::vector<std::string> roots_;
    std::size_t selection_ = 0;
    Sort sort_ = Sort::Title;
    std::string filter_;
    bool filter_editing_ = false;
    std::string status_;

    // layout
    int scale_ = 2;
    int columns_ = 3;
    int card_w_ = 0, card_h_ = 0, thumb_h_ = 0, gap_ = 0;
    UiRect grid_{};
    int scroll_rows_ = 0;
    int visible_rows_ = 1;
    int hover_ = -1;
};

} // namespace skyroads
