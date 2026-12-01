// Game library browser: the top-level SkyRoads Definitive interface.
// Pure presentation/interaction model; the SDL shell feeds it input and
// presents its canvas.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "ui_canvas.hpp"

namespace skyroads {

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
    std::vector<std::string> notes;  // limitations and diagnostics
    std::vector<std::uint8_t> thumbnail;  // RGBA 320x200, may be empty
};

struct LauncherInput {
    enum class Kind {
        Up, Down, Left, Right, Confirm, Back, PageUp, PageDown, Home, End,
        Refresh, CycleSort, ToggleFilterEditing, Backspace, Text,
        Click, DoubleClick, Wheel, Motion, Drop, Editor,
    } kind;
    float x = 0, y = 0;  // canvas pixels for pointer events; wheel delta in y
    std::string text;

    LauncherInput(Kind k, float px = 0, float py = 0, std::string t = {})
        : kind(k), x(px), y(py), text(std::move(t)) {}
};

struct LauncherCommand {
    enum class Kind { None, Launch, Edit, Quit, Refresh, Import } kind = Kind::None;
    std::string id;    // entry id for Launch/Edit
    std::string path;  // for Import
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

private:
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
