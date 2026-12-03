// Game library browser: the top-level SkyRoads Definitive interface.
// Pure presentation/interaction model; the SDL shell feeds it input and
// presents its canvas.
//
// Pages: the grid of games and packs (with a New pack tile), a game page
// (the original road grid) and a pack page (its map list). Maps are copied
// into your packs from either page: mark them (Space) and choose a pack,
// or start from a pack's "Copy maps in" and pick them.
#pragma once

#include <functional>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include "background_chooser.hpp"
#include "edition.hpp"
#include "picture_grid.hpp"
#include "ui_canvas.hpp"

namespace skyroads {

struct LauncherRoad {
    bool present = true;
    std::uint32_t finished = 0;     // original SKYROADS.CFG counter
    std::uint32_t attempts = 0;
    std::uint32_t completions = 0;
    std::uint32_t best_ticks = 0;   // 0 = none
    bool ghost = false;             // a recorded run can be watched
};

struct LauncherMap {
    std::string id;
    std::string name;
    std::string section;   // heading shown before this map
    int world = 0;
    std::string game;      // edition whose world it shows; empty = the pack's base game
    bool own_picture = false;
    std::string look_label;  // "World 3", "World 3 of ...", "Own picture"
    std::string look_note;   // its world is a stand-in: which edition has the real one
    LauncherRoad stats;
};

// One stored run in the replay browser (the shell lists them).
struct LauncherRun {
    std::string label;     // "Best time", a saved run's name, "1 Dec 22:10"
    std::string detail;    // how it ended (replay_outcome): "Finished 0:42.31", "Crashed 0:12.40"
    std::string path;      // its file
    std::string name;      // a saved run's name (for Rename)
    bool watchable = true; // recorded on this version of the road
    bool saved = false;
};

enum class RunAction { Watch, Race, Keep, Rename, Delete };

struct LauncherCard {
    std::string id;
    std::string title;
    std::string subtitle;      // edition · language · year, or the pack's maps and author
    std::string source;
    Compatibility compatibility = Compatibility::Verified;  // a game: how its files were recognized
    std::string language;
    int year = 0;
    std::string edition;       // edition profile id (a game), or the base game's (a pack)
    std::size_t roads = 0;
    std::size_t completed = 0;
    bool playable = true;
    std::vector<std::uint8_t> thumbnail;  // RGBA 320x200, may be empty
    std::vector<LauncherRoad> road_list;  // a game: its 30 roads
    // RGBA 320x200 of the edition's own road-select background (GOMENU):
    // world names are cropped from it (the names exist only as pixels).
    std::vector<std::uint8_t> road_select_art;
    // RGBA 320x138 of each world's background (WORLDn), for thumbnails;
    // without them the road-select art's small thumbnails are used.
    std::vector<std::vector<std::uint8_t>> world_art;
    // A pack.
    bool pack = false;
    bool own_pack = false;     // yours: editable
    bool deletable = false;    // its folder or ZIP holds only this pack: it can be deleted
    std::string author;
    std::string description;
    std::string base_note;     // plays with another edition than it was made with
    std::vector<LauncherMap> maps;
};

struct LauncherInput {
    enum class Kind {
        Up, Down, Left, Right, Confirm, Back, PageUp, PageDown, Home, End,
        Refresh, CycleSort, ToggleFilterEditing, Backspace, Text,
        Click, DoubleClick, Wheel, Motion, Drop, Editor, Settings, Watch,
        Scroll,      // a finger drags the content: y (x) = canvas pixels it moves
        Context,     // right click at (x, y); x < 0: the selected item (gamepad, Menu key)
        Mark,        // Space: mark a road or map for copying
        NewMap,      // N
        CopyIn,      // C
        MapMenu,     // M
        PackMenu,    // P
        Delete,      // Del
        Runs,        // the selected road's or map's replays (a touch footer button)
        Drag,        // the pointer moves with the left button held (x, y)
        Release,     // the left button is let go (x, y)
        StepBack,    // a settings row's value one back: a right click at (x, y) in the settings panel
    } kind;
    float x = 0, y = 0;  // canvas pixels for pointer events; wheel delta in y
    std::string text;
    bool touch = false;  // a finger: a tap opens what it lands on

    LauncherInput(Kind k, float px = 0, float py = 0, std::string t = {})
        : kind(k), x(px), y(py), text(std::move(t)) {}

    // From a key, a gamepad or a footer button: it has no pointer position
    // (Context is then for the selected item).
    static LauncherInput keyed(Kind k) { return {k, -1, -1}; }
    // A key that is no input of its own: the pointer over nothing. (A page
    // drops its hover highlight for it, so the highlight goes while the
    // keyboard is used.)
    static LauncherInput pointer_away() { return {Kind::Motion, -1, -1}; }
};

// Changes to a pack, carried out by the shell (PackEdit).
enum class PackAction {
    // A map's:
    NewMap,         // a new map after this one (without one: at the end)
    RenameMap, SetSection,  // `text`
    DuplicateMap, MoveUp, MoveDown, RemoveMap,
    SetWorld,       // `world` of `edition`
    ChoosePicture,  // the map's own background picture
    // The pack's:
    SetName, SetAuthor, SetDescription,  // `text`
    ChooseTitleImage, ClearTitleImage,
    ExportZip, ExportDos, EditCopy, DeletePack,
};

// What the library asks the shell to do: one of these, or nothing
// (std::monostate). `id` is a card's id; a road is 1..30 of a game or the
// map 1..N of a pack.
struct QuitLauncher {};
struct RefreshLibrary {};
struct OpenSettings {};
struct ImportFile {
    std::string file;  // a folder or ZIP dropped on the window
};
struct LaunchRoad {
    std::string id;
    std::size_t road = 0;  // 0: the original game, from its intro
};
struct WatchBest {  // the road's or map's best replay
    std::string id;
    std::size_t road = 0;
};
struct ShowReplays {  // list the road's or map's replays (LibraryView::show_runs)
    std::string id;
    std::size_t road = 0;
};
struct ReplayOp {  // one replay of that list
    std::string id;
    std::size_t road = 0;
    RunAction action = RunAction::Watch;
    std::string file;
    std::string name = {};  // Rename: the new name
};
struct EditMap {
    std::string id;
    std::size_t map = 0;
};
struct CreatePack {
    std::string name;
};
struct CopyMaps {
    std::string source;              // the card they come from
    std::vector<std::size_t> roads;  // its roads or maps
    std::string target_pack;         // one of your packs; empty: into a new pack
    std::string new_pack_name = {};  // that new pack's name
};
struct PackEdit {
    std::string pack;
    std::size_t map = 0;  // 0: the pack itself
    PackAction action = PackAction::NewMap;
    std::string text = {};     // a name, a heading, an author, a description
    int world = 0;             // SetWorld: 0..9
    std::string edition = {};  // SetWorld: the game the world comes from ("" = the pack's base)
};

using LauncherCommand = std::variant<std::monostate, QuitLauncher, RefreshLibrary, OpenSettings, ImportFile,
                                     LaunchRoad, WatchBest, ShowReplays, ReplayOp, EditMap, CreatePack, CopyMaps,
                                     PackEdit>;

class LibraryView {
public:
    // The text field being typed into (a prompt, the search), in canvas
    // pixels; empty when none. The shell keeps the on-screen keyboard off it.
    UiRect text_field() const { return text_field_; }
    // Touch mode (the latest input was a finger) and the 48 dp touch target
    // in canvas pixels.
    void set_touch(bool touch, int target) {
        touch_ = touch;
        touch_target_ = target;
        chooser_.set_touch(touch, target);
    }
    enum class Sort { Title, Year, Language, Completion };

    void set_cards(std::vector<LauncherCard> cards);
    void set_status(std::string status) { status_ = std::move(status); }
    void set_library_roots(std::vector<std::string> roots) { roots_ = std::move(roots); }
    void select_id(const std::string& id);

    LauncherCommand handle(const LauncherInput& input);
    void draw(UiCanvas& canvas, double time_seconds);

    const LauncherCard* selected() const;
    // While a text prompt is open (or the search is being typed) the shell
    // sends typed text and keeps shortcut letters out.
    bool filter_editing() const { return filter_editing_ || modal_.kind == Modal::Kind::Text; }
    bool modal_open() const { return modal_.kind != Modal::Kind::None || chooser_.active(); }
    // A game's road select or a pack's map list is open.
    bool on_game_page() const { return page_ == Page::Game; }
    bool on_pack_page() const { return page_ == Page::Pack; }
    // Pictures for the background chooser.
    void set_picture_source(PictureSource source) { pictures_ = std::move(source); }
    // When a road or pack map is selected: its 1-based number and the
    // canvas rectangle the shell should fill with a live 3D preview.
    bool road_preview(std::size_t& road, UiRect& rect) const;
    // Opens the selected card's page (game or pack) on a road or map.
    void open_page(std::size_t road = 0);
    // The replay browser of one road or map: its stored runs, each with
    // Watch, Save replay, Rename and Delete. `cursor` reselects a row.
    void show_runs(const std::string& id, std::size_t road, std::string title,
                   std::vector<LauncherRun> runs, std::size_t cursor = 0);

private:
    enum class Page { Grid, Game, Pack };

    struct Modal {
        enum class Kind { None, Menu, Text } kind = Kind::None;
        std::string title;
        std::string message;
        struct Option {
            std::string label;
            std::function<LauncherCommand()> choose;
            std::string detail;  // right-aligned (times)
            Option(std::string l, std::function<LauncherCommand()> c, std::string d = {})
                : label(std::move(l)), choose(std::move(c)), detail(std::move(d)) {}
        };
        std::vector<Option> options;
        std::size_t cursor = 0;
        std::size_t first = 0;   // first visible option (long lists scroll)
        std::size_t page = 1;    // options that fit
        std::string text;
        std::function<LauncherCommand(const std::string&)> done;
        std::vector<UiRect> rects;
        UiRect frame{};
        UiRect ok{}, cancel{};  // text prompt buttons
    };

    // Clickable footer hints: each acts like its key.
    struct FooterButton {
        std::string key;    // "Enter", "M"; empty: none
        std::string label;  // "Play", "Options"
        LauncherInput::Kind kind;
        UiRect rect{};
        std::string brief{};  // the label in a row too narrow for all of them ("Watch"); empty: the same
    };
    // A row of buttons whose bottom edge is at `bottom`: "Enter Play". With
    // touch, the buttons are at least a touch target tall, share the width,
    // and show the action alone ("Play").
    void draw_footer(UiCanvas& canvas, int x, int bottom, int width, std::vector<FooterButton> buttons,
                     Rgba colour);
    // The footer row's height (for the layout above it).
    int footer_row() const { return touch_ ? std::max(11 * scale_, touch_target_) : 11 * scale_; }
    bool touch_ = false;
    int touch_target_ = 0;  // canvas pixels
    int modal_row_h_ = 16;         // a pop-up list's row pitch (as last drawn)
    float modal_scroll_rest_ = 0;  // finger scrolling not yet a whole row
    UiRect text_field_{};          // a prompt's text field (as last drawn)

    LauncherCommand handle_grid(const LauncherInput& input);
    LauncherCommand handle_game_page(const LauncherInput& input);
    LauncherCommand handle_pack_page(const LauncherInput& input);
    LauncherCommand handle_modal(const LauncherInput& input);
    void draw_grid(UiCanvas& canvas, double time_seconds);
    void draw_game_page(UiCanvas& canvas, double time_seconds);
    void draw_pack_page(UiCanvas& canvas, double time_seconds);
    void draw_modal(UiCanvas& canvas, double time_seconds);
    void draw_preview_box(UiCanvas& canvas, const LauncherCard& card, bool show_thumbnail);
    int road_hit(float x, float y) const;

    void open_menu(std::string title, std::vector<Modal::Option> options, std::string message = {});
    void open_prompt(std::string title, std::string text,
                     std::function<LauncherCommand(const std::string&)> done);
    // "Copy to a pack" for the marked roads/maps (or the selected one).
    void open_copy_menu(const LauncherCard& source, std::vector<std::size_t> roads);
    void open_map_menu();
    void open_pack_menu();
    void open_road_menu();      // a road on a game page
    void open_card_menu();      // a game or pack in the grid
    void open_background_chooser();
    std::vector<std::size_t> marked_or_cursor() const;

    Page page_ = Page::Grid;
    int road_cursor_ = 0;            // game: 0 = play from intro, 1..30; pack: 1..N
    int hover_road_ = -1;
    int map_scroll_ = 0;             // pack page: first visible list line
    int map_line_h_ = 14;            // its line pitch (as last drawn)
    float map_scroll_rest_ = 0;      // finger scrolling not yet a whole line
    int map_cursor_shown_ = -1;      // the cursor the list last brought into view
    UiRect preview_rect_{};
    std::vector<UiRect> road_rects_; // game: 0..30; pack: 1..N (index 0 unused)
    std::set<std::size_t> marks_;    // marked roads/maps (1-based) on the open page
    // Copying maps into a pack chosen first (pack page "Copy maps in").
    std::string copy_target_;        // pack id
    std::string copy_target_name_;
    Modal modal_;
    BackgroundChooser chooser_;
    std::string chooser_pack_;
    std::size_t chooser_map_ = 0;
    PictureSource pictures_;
    std::vector<FooterButton> footer_;
    std::vector<FooterButton> header_buttons_;  // the grid header's sort, refresh, search

    void rebuild_visible();
    void layout(int width, int height);
    void ensure_visible();
    int hit_test(float x, float y) const;
    // The New pack tile: not while searching or copying, nor in an empty
    // library (a pack needs a game, and the page says how to add one).
    bool new_pack_tile() const { return filter_.empty() && copy_target_.empty() && !cards_.empty(); }
    // The folder an empty library names for the player's games. The shell
    // lists the user's own games folder last; on Android that one is the
    // app's private storage, and the one before it can be reached over USB.
    std::string games_folder() const {
        if (roots_.empty()) return {};
#if defined(__ANDROID__)
        if (roots_.size() >= 2) return roots_[roots_.size() - 2];
#endif
        return roots_.back();
    }
    std::size_t grid_items() const { return visible_.size() + (new_pack_tile() ? 1 : 0); }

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
    // Lines the cards' titles and details wrap to (the same on every card).
    int title_lines_ = 1, detail_lines_ = 1;
    UiRect grid_{};
    int scroll_y_ = 0;  // grid: canvas pixels scrolled (a finger drags it smoothly)
    int row_pitch() const { return card_h_ + gap_; }
    void scroll_grid_by(int pixels);  // clamped to the grid's content
    int visible_rows_ = 1;
    int hover_ = -1;
};

} // namespace skyroads
