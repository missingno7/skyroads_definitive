// Integrated track editor view: a top-down tile editor drawn into a
// UiCanvas. Pure presentation/interaction model in the LibraryView mould:
// the SDL shell feeds EditorInput events, draws the canvas each frame,
// performs the returned EditorCommand (play, the 3D view in the side slot,
// file dialogs) and may paint the live 3D view into preview_rect().
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "editor_document.hpp"
#include "ui_canvas.hpp"

namespace skyroads {

struct EditorInput {
    enum class Kind {
        Key,            // key press (repeats allowed); see `key`, `ch`, modifiers
        Text,           // UTF-8 text input; only consumed while a field is edited
        PointerDown,    // `button` pressed at (x, y)
        PointerUp,      // `button` released at (x, y)
        PointerMotion,  // pointer moved to (x, y) (buttons may be held)
        Wheel,          // wheel delta in (wheel_x, wheel_y), pointer at (x, y)
        PointerCancel,  // the press was the start of a two-finger gesture: undo what it began
    } kind = Kind::Key;

    enum class Key {
        None, Char,  // Char: printable key in `ch` (unshifted ASCII of the key, e.g. 'a', '1', '=')
        Up, Down, Left, Right, PageUp, PageDown, Home, End,
        Insert, Delete, Backspace, Enter, Escape, Tab,
        F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    } key = Key::None;
    char ch = 0;
    bool shift = false, ctrl = false, alt = false;

    float x = 0, y = 0;                 // canvas pixels
    float wheel_x = 0, wheel_y = 0;     // positive y = away from the user (scroll forward)
    int button = 1;                     // 1 left, 2 middle, 3 right
    std::string text;

    static EditorInput key_press(Key k, bool shift = false, bool ctrl = false, bool alt = false) {
        EditorInput i;
        i.kind = Kind::Key;
        i.key = k;
        i.shift = shift;
        i.ctrl = ctrl;
        i.alt = alt;
        return i;
    }
    static EditorInput character(char c, bool shift = false, bool ctrl = false, bool alt = false) {
        EditorInput i = key_press(Key::Char, shift, ctrl, alt);
        i.ch = c;
        return i;
    }
    static EditorInput pointer(Kind k, float px, float py, int b = 1) {
        EditorInput i;
        i.kind = k;
        i.x = px;
        i.y = py;
        i.button = b;
        return i;
    }
};

struct EditorCommand {
    enum class Kind {
        None,
        Playtest,         // play the map starting at `row`
        Preview3D,        // F6: the live 3D view in preview_rect() on or off
        Save,             // save the map into its pack
        Background,       // choose the map's background
        Quit,             // leave the editor (shell checks for unsaved changes)
        PreviousMap,      // the pack's map before / after this one
        NextMap,
    } kind = Kind::None;
    std::size_t row = 0;
};

class EditorView {
public:
    // One map row's height on the canvas (touch scrolling moves rows).
    int row_pixels() const { return cell_h_ > 0 ? cell_h_ : 1; }
    enum class Tool { Paint, Select, Fill, Pick, Erase };

    EditorView();
    explicit EditorView(EditorDocument document);

    EditorDocument& document() { return doc_; }
    void set_document(EditorDocument document);

    EditorCommand handle(const EditorInput& input);
    void draw(UiCanvas& canvas, double time_seconds);
    // Touch (the latest input was a finger): finger-sized controls, every
    // action on a button, no key names. `target` is the smallest comfortable
    // touch target in canvas pixels. Takes effect at the next layout.
    void set_touch(bool touch, int target);
    // Whether the pack has a map before / after this one (touch: arrows by
    // the name; keys: Alt+PgUp/PgDn in the shell).
    void set_map_neighbours(bool previous, bool next) {
        has_previous_map_ = previous;
        has_next_map_ = next;
    }
    // The text field being typed into (canvas pixels; empty when none), so
    // an on-screen keyboard can keep it in view.
    UiRect text_field_rect() const { return field_ != Field::None ? field_rect_ : UiRect{}; }
    // Touch: the side panel's page.
    enum class Panel { Brush, Level, Colours };
    void set_panel(Panel p) { panel_ = p; panel_scroll_ = 0; }
    // Computes the layout for a canvas size; draw() calls it. Call it once
    // before the first handle() if input can arrive before the first frame.
    void layout(int width, int height);

    // Area the shell may fill with a live 3D preview (after draw()).
    UiRect preview_rect() const { return preview_; }
    void set_preview_active(bool active) { preview_active_ = active; }
    bool preview_active() const { return preview_active_; }
    // The map's length (the Rows field, its - and +): longer at once,
    // shorter at once down to the last row with something on it, and below
    // that only after asking (a dialog: Enter or SHORTEN, Esc or CANCEL).
    void request_rows(std::size_t rows);
    std::size_t rows_question() const { return pending_rows_; }  // 0: not asking

    // The cell the side 3D preview looks at: the one under the pointer,
    // else the cursor.
    CellPos preview_focus() const {
        return hover_valid_ && drag_ == Drag::None && hover_.row < doc_.rows() ? hover_ : cursor_;
    }
    std::size_t focus_row() const { return preview_focus().row; }
    // Fraction 0..1 along the lane axis of that cell (for preview cameras).
    double focus_lane() const { return (double(preview_focus().lane) + 0.5) / double(kRoadLanes); }

    // ---- 3D editing: the main area shows the road through the game's own
    // lens instead of the top-down grid (F7 or the 2D/3D button). The shell
    // renders the road into view3d_rect() from camera_row() and draws
    // draw_overlay3d() over it; tools, selection and undo are shared with 2D.
    bool view3d() const { return view3d_; }
    void set_view3d(bool on);
    UiRect view3d_rect() const { return view3d_rect_; }
    double camera_row() const { return camera_row_; }
    void set_pixel_aspect_vga(bool vga) { vga_aspect_ = vga; }
    // Outlines of the cursor, selection and hovered cell, drawn into an
    // overlay canvas the size of view3d_rect() (transparent elsewhere).
    void draw_overlay3d(UiCanvas& overlay, double time_seconds) const;
    // The cell under a point of the 3D view (canvas pixels).
    bool cell_at3d(float x, float y, CellPos& out) const;
    // Where the middle of a cell's top shows in the 3D view (false: out of
    // the lens's range).
    bool cell_center3d(std::size_t row, std::size_t lane, float& x, float& y) const;

    void set_status(std::string message, bool error = false);
    // Undo / redo one step and say which ("Undid fill").
    void undo_step();
    void redo_step();
    // While a text field (the map's name, one of its settings) is being typed
    // into, the shell turns on text input and sends EditorInput::Kind::Text.
    bool text_editing() const { return field_ != Field::None; }
    // The map's background ("World 3"), shown among the map's settings as a
    // button that chooses another (empty: no row).
    void set_background_label(std::string label) { background_label_ = std::move(label); }

    // ---- state (also used by tests and the snapshot tool)
    void set_tool(Tool t) { tool_ = t; }
    const CellBrush& brush() const { return brush_; }
    void set_brush(const CellBrush& b) { brush_ = b; }
    CellPos cursor() const { return cursor_; }
    void set_cursor(CellPos p);
    bool has_selection() const { return has_selection_; }
    CellRect selection() const { return selection_; }
    void set_selection(const CellRect& r);
    void clear_selection() { has_selection_ = false; }
    void scroll_to_row(std::size_t bottom_row);
    std::size_t scroll_row() const { return scroll_row_; }
    int zoom() const { return zoom_; }
    void set_zoom(int z);
    void select_palette_entry(std::uint8_t index);

    bool show_grid = true;
    bool show_row_numbers = true;
    bool show_specials = true;
    bool show_structures = true;  // editor.c F1 "buildings"
    bool derive_shades = true;    // palette edits re-run ray_trace for that entry (Advanced)
    // Colours: Basic shows one colour per group (road colours, wall, tunnel)
    // with its shades always derived; Advanced every palette entry.
    void set_palette_advanced(bool advanced) { palette_advanced_ = advanced; }

    // Grid cell under a canvas point, if any.
    bool cell_at(float x, float y, CellPos& out) const;
    UiRect cell_rect(std::size_t row, std::size_t lane) const;

private:
    enum class Action {
        None, Tool, Structure, BrushStructureToggle, DeckColour, BrushDeckToggle, TopColour, BrushTopToggle,
        Special, PaletteEntry, ChannelMinus, ChannelPlus, ChannelBar, DeriveToggle, DeriveAll, PaletteRestore,
        ConfigMinus, ConfigPlus, ConfigEdit, NameEdit, RowsApply, RowsCancel, Overlay, Command, Undo, Redo, Issue, ZoomIn, ZoomOut,
        View3D,
        // Touch buttons for what keys do.
        PlayHere, PanelTab, SelectAll, Deselect, Copy, Cut, Paste, Duplicate, InsertRows, DeleteRows, Clear,
        FieldDone,
        PaletteTab, PaletteDefault,
    };
    enum class Field { None, Gravity, Fuel, Oxygen, Rows, Name };
    // What the grid shows or hides (the SHOW buttons).
    enum class Overlay { Grid, RowNumbers, Specials, Structures };
    // What a hit carries besides its action: the command, map setting or
    // overlay its button stands for, or a number (a colour, a palette entry
    // or channel, the position of a tool, structure, tab or issue).
    struct HitArg {
        int number = 0;
        EditorCommand::Kind command = EditorCommand::Kind::None;  // Action::Command
        Field field = Field::None;                                // ConfigMinus, ConfigPlus, ConfigEdit
        Overlay overlay = Overlay::Grid;                          // Action::Overlay
        HitArg(int n = 0) : number(n) {}
        HitArg(EditorCommand::Kind k) : command(k) {}
        HitArg(Field f) : field(f) {}
        HitArg(Overlay o) : overlay(o) {}
    };
    struct Hit {
        UiRect rect;
        Action action;
        HitArg arg;
    };
    enum class Drag { None, Paint, Select, Fill, Pan, Minimap, Channel };

    void reset_view_state();
    void hit(UiRect r, Action a, HitArg arg = {}) { hits_.push_back({r, a, arg}); }
    EditorCommand on_key(const EditorInput& in);
    EditorCommand on_pointer_down(const EditorInput& in);
    void on_pointer_motion(const EditorInput& in);
    EditorCommand on_pointer_up(const EditorInput& in);
    void on_pointer_cancel();
    EditorCommand activate(const Hit& h, const EditorInput& in);
    // The edits keys and touch buttons share (Copy, Insert rows, ...).
    void run_edit(Action a);
    void move_cursor(long drow, long dlane, bool extend);
    void ensure_cursor_visible();
    void apply_at_cursor(const CellBrush& b, const std::string& label);
    CellRect target_rect() const;  // selection or cursor cell
    void nudge_config(Field field, int delta);  // gravity, fuel or oxygen
    void nudge_channel(std::uint8_t entry, int channel, int delta);
    void commit_field();
    void pick(CellPos p);
    void refresh_validation(double t);
    void minimap_scroll(float y);
    std::size_t visible_rows() const;

    void draw_top_bar(UiCanvas& cv, double t);
    void draw_tools(UiCanvas& cv);
    void draw_grid(UiCanvas& cv, double t);
    // A grid cell from above; `word` in place of the document's (the brush
    // ghost) and `alpha` to see through it.
    void draw_cell(UiCanvas& cv, UiRect r, std::size_t row, std::size_t lane, std::uint16_t word,
                   std::uint8_t alpha = 255);
    // A cell word seen from the front (the structure buttons); `structures`
    // false draws only the deck.
    void draw_cell_picture(UiCanvas& cv, UiRect r, std::uint16_t word, std::uint8_t alpha, bool structures) const;
    // The cell the ship starts on (the game's initial position: row 3, the
    // middle lane), and its marker: a chevron pointing along the road.
    static CellPos start_cell();
    void draw_start_marker(UiCanvas& cv) const;
    // The BRUSH sample: what the brush makes of an empty cell, drawn as the
    // structure buttons draw theirs; and the brush in words, a line or two
    // ("Tall wall," and "deck 5, top 3").
    void draw_brush_sample(UiCanvas& cv, UiRect r) const;
    std::vector<std::string> brush_summary() const;
    // Back to the colours the map was opened with, or to the editor's own.
    void revert_colours();
    void default_colours();
    void draw_minimap(UiCanvas& cv);
    void draw_right(UiCanvas& cv, double t);
    void draw_status(UiCanvas& cv, double t);
    // The map check (left) and the status or cursor position (right).
    void draw_status_line(UiCanvas& cv, UiRect r, int y, UiRect issue_hit, double t);
    int button(UiCanvas& cv, UiRect r, const std::string& label, bool active, Action a, HitArg arg = {},
               bool enabled = true);

    // ---- touch layout (see set_touch)
    void layout_touch(int width, int height);
    void draw_touch(UiCanvas& cv, double t);
    void draw_top_bar_touch(UiCanvas& cv);
    void draw_rail_touch(UiCanvas& cv);
    void draw_panel_touch(UiCanvas& cv, double t);
    int draw_brush_page(UiCanvas& cv, int x0, int y, int w);    // each returns the y below its content
    int draw_level_page(UiCanvas& cv, int x0, int y, int w, double t);
    int draw_colours_page(UiCanvas& cv, int x0, int y, int w);
    void draw_bottom_touch(UiCanvas& cv);
    void draw_field_banner(UiCanvas& cv, double t);
    void structure_button(UiCanvas& cv, UiRect r, std::size_t i, bool with_key);
    void clamp_panel_scroll();
    int touch_row() const;  // a finger-sized row (smaller than a button)
    Rgba pal(std::uint8_t index) const;

    EditorDocument doc_;
    LevelPalette loaded_palette_{};

    Tool tool_ = Tool::Paint;
    CellBrush brush_;
    CellPos cursor_{};
    CellPos anchor_{};
    bool has_selection_ = false;
    CellRect selection_{};
    std::size_t scroll_row_ = 0;
    int zoom_ = 3;
    bool zoom_chosen_ = false;
    std::uint8_t palette_index_ = 1;
    bool palette_advanced_ = false;
    // Whether an edit of a group's colour re-derives its shades (always in
    // Basic; the touch layout's colours page is the full palette).
    bool derive_now() const { return derive_shades || (!palette_advanced_ && !touch_); }
    bool preview_active_ = false;

    Drag drag_ = Drag::None;
    CellPos drag_last_{};
    float pan_origin_y_ = 0;
    std::size_t pan_origin_row_ = 0;
    int drag_channel_ = 0;
    bool hover_valid_ = false;
    CellPos hover_{};
    float pointer_x_ = -1, pointer_y_ = -1;

    Field field_ = Field::None;
    std::string field_text_;
    std::string background_label_;

    // 3D editing
    bool view3d_ = false;
    double camera_row_ = 0.0;   // the camera's road row (fractional)
    double pan_origin_camera_ = 0.0;
    bool vga_aspect_ = true;
    UiRect view3d_rect_{};
    // Screen position (canvas pixels) of a world point, false when it is
    // outside the lens's depth range.
    bool to_screen3d(float x, float y, float z, float& sx, float& sy) const;
    float cell_top3d(std::size_t row, std::size_t lane) const;
    void follow_cursor3d();
    // The brush's ghost (Paint over a cell): whether to show it, and the
    // cell it shows (the brush applied to the cell under the pointer).
    bool painting_ghost() const;
    std::uint16_t ghost_word() const;
    void draw_ghost3d(UiCanvas& overlay) const;
    void apply_rows(std::size_t rows);
    void draw_rows_confirm(UiCanvas& cv);
    std::size_t pending_rows_ = 0;  // 0: not asking
    // The grid (F2) on the cells' tops, hidden where blocks and tubes hide it.
    void draw_grid3d(UiCanvas& overlay) const;

    std::string status_;
    bool status_error_ = false;
    double status_time_ = -1;
    double now_ = 0;

    std::vector<RoadIssue> issues_;
    std::uint64_t issues_revision_ = ~std::uint64_t(0);
    double issues_time_ = -1e9;
    std::size_t issue_cursor_ = 0;

    // touch
    bool touch_ = false;
    int touch_target_ = 0;
    bool has_previous_map_ = false, has_next_map_ = false;
    Panel panel_ = Panel::Brush;
    UiRect panel_tabs_{}, panel_body_{}, bottom_{};
    int panel_scroll_ = 0, panel_content_h_ = 0;
    bool panel_press_ = false, panel_dragging_ = false;  // a finger on the panel: a tap or a scroll
    float panel_press_x_ = 0, panel_press_y_ = 0;
    int panel_scroll_origin_ = 0;
    UiRect field_rect_{};

    // layout
    int s_ = 1;
    int width_ = 0, height_ = 0;
    UiRect top_{}, tools_{}, grid_area_{}, grid_{}, gutter_{}, minimap_{}, right_{}, preview_{}, status_bar_{};
    int cell_w_ = 16, cell_h_ = 8;
    std::vector<Hit> hits_;
};

} // namespace skyroads
