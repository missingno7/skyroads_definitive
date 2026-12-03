#include "editor_view.hpp"
#include "editor_view_style.hpp"

#include "gameplay_core.hpp"
#include "product_presentation.hpp"
#include "product_scene_mesh.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace skyroads {

using namespace editor_style;

namespace {
// The group an entry belongs to in the Basic colours: its base entry (a road
// colour's top, the wall's, the tunnel's). The fixed surface effects are not
// edited there: road colour 1 stands in.
std::uint8_t palette_group(std::uint8_t e) {
    std::uint8_t base = 1;
    if (e >= 1 && e <= 15) base = e;
    else if (e >= 16 && e <= 60) base = std::uint8_t((e - 1) % 15 + 1);
    else if (e >= kWallColour && e <= kWallInside) return kWallColour;
    else if (e >= kTunnelFront && e <= kTunnelSide4) return kTunnelColour;
    return is_special_colour(base) ? std::uint8_t(1) : base;
}
} // namespace

EditorView::EditorView() : EditorView(EditorDocument()) {}

EditorView::EditorView(EditorDocument document) : doc_(std::move(document)) { reset_view_state(); }

void EditorView::set_document(EditorDocument document) {
    doc_ = std::move(document);
    reset_view_state();
}

void EditorView::reset_view_state() {
    loaded_palette_ = doc_.road().palette;
    brush_ = CellBrush{};
    brush_.set_slab = true;
    brush_.slab = 1;
    cursor_ = {0, 3};
    anchor_ = cursor_;
    has_selection_ = false;
    scroll_row_ = 0;
    drag_ = Drag::None;
    field_ = Field::None;
    issues_revision_ = ~std::uint64_t(0);
    issues_time_ = -1e9;
    issue_cursor_ = 0;
    palette_index_ = 1;
    status_.clear();
}

void EditorView::undo_step() {
    const std::string label = doc_.undo_label();
    if (doc_.undo()) set_status(label.empty() ? "Undone" : "Undid " + label);
}

void EditorView::redo_step() {
    const std::string label = doc_.redo_label();
    if (doc_.redo()) set_status(label.empty() ? "Redone" : "Redid " + label);
}

void EditorView::set_status(std::string message, bool error) {
    status_ = std::move(message);
    status_error_ = error;
    status_time_ = now_;
}

void EditorView::set_cursor(CellPos p) {
    const std::size_t max_row = std::max<std::size_t>(1, doc_.rows()) - 1;
    cursor_ = {std::min(p.row, max_row), std::min<std::size_t>(p.lane, kRoadLanes - 1)};
    anchor_ = cursor_;
    ensure_cursor_visible();
}

void EditorView::set_selection(const CellRect& r) {
    selection_ = r;
    has_selection_ = !r.empty();
}

void EditorView::set_zoom(int z) {
    const std::size_t focus = cursor_.row;
    zoom_ = std::clamp(z, 0, kZoomCount - 1);
    zoom_chosen_ = true;
    if (width_ > 0) {
        layout(width_, height_);
        const std::size_t vis = visible_rows();
        scroll_to_row(focus > vis / 2 ? focus - vis / 2 : 0);
    }
}

void EditorView::select_palette_entry(std::uint8_t index) {
    if (index < kRoadsPaletteColorCount) palette_index_ = index;
}

std::size_t EditorView::visible_rows() const { return cell_h_ > 0 ? std::size_t(std::max(1, grid_.h / cell_h_)) : 1; }

void EditorView::scroll_to_row(std::size_t bottom_row) {
    const std::size_t vis = visible_rows();
    const std::size_t total = doc_.rows() + 8;  // a little air past the end
    const std::size_t max_scroll = total > vis ? total - vis : 0;
    scroll_row_ = std::min(bottom_row, max_scroll);
}

void EditorView::ensure_cursor_visible() {
    const std::size_t vis = visible_rows();
    const std::size_t margin = std::min<std::size_t>(2, vis / 4);
    if (cursor_.row < scroll_row_ + margin) {
        scroll_to_row(cursor_.row > margin ? cursor_.row - margin : 0);
    } else if (cursor_.row + margin >= scroll_row_ + vis) {
        scroll_to_row(cursor_.row + margin + 1 - vis);
    }
}

// ------------------------------------------------------------------ layout

void EditorView::set_touch(bool touch, int target) {
    if (touch != touch_) {
        // Each layout starts at its own sensible zoom.
        zoom_chosen_ = false;
        panel_press_ = panel_dragging_ = false;
        hover_valid_ = false;
    }
    touch_ = touch;
    touch_target_ = target;
}

void EditorView::layout(int width, int height) {
    width_ = width;
    height_ = height;
    if (touch_) {
        layout_touch(width, height);
    } else {
        s_ = std::max(1, std::min(width / 640, height / 400));
        const int s = s_;
        top_ = {0, 0, width, 18 * s};
        status_bar_ = {0, height - 26 * s, width, 26 * s};
        bottom_ = {};
        panel_tabs_ = panel_body_ = {};
        const int body_y = top_.h;
        const int body_h = std::max(1, status_bar_.y - body_y);
        tools_ = {0, body_y, 160 * s, body_h};
        right_ = {width - 184 * s, body_y, 184 * s, body_h};
        grid_area_ = {tools_.w, body_y, std::max(1, right_.x - tools_.w), body_h};
        preview_ = {right_.x + 6 * s, right_.y + 16 * s, right_.w - 12 * s, (right_.w - 12 * s) * 9 / 16};
    }
    const int s = s_;

    const int gutter_w = 30 * s;
    const int mini_w = 7 * 2 * s + 2 * s;
    const int avail_w = grid_area_.w - gutter_w - mini_w - 16 * s;
    const int full_h = grid_area_.h - 30 * s;  // zoom buttons above, lane labels below
    if (!zoom_chosen_) {
        // First layout: the largest zoom that still shows about 36 rows (12
        // by touch: rows a finger can hit, two fingers pinch for more).
        const int rows_wanted = touch_ ? 12 : 36;
        zoom_ = 0;
        for (int z = 0; z < kZoomCount; ++z) {
            if (kZoomLevels[z] * s * rows_wanted <= full_h) zoom_ = z;
        }
        // On a small screen a finger's row matters more than seeing twelve.
        while (touch_ && zoom_ + 1 < kZoomCount && kZoomLevels[zoom_] * s * 3 < touch_target_) ++zoom_;
        zoom_chosen_ = true;
    }
    cell_h_ = kZoomLevels[std::clamp(zoom_, 0, kZoomCount - 1)] * s;
    // Lanes are wider than rows are long; use spare width up to 3:1.
    cell_w_ = std::clamp(avail_w / int(kRoadLanes), std::max(cell_h_ * 2, 10 * s), std::max(cell_h_ * 3, 12 * s));
    cell_w_ = std::max(4 * s, std::min(cell_w_, avail_w / int(kRoadLanes)));
    const int grid_w = cell_w_ * int(kRoadLanes);
    const int grid_x = grid_area_.x + gutter_w + 4 * s + std::max(0, (avail_w - grid_w) / 2);
    const int rows = std::max(1, full_h / cell_h_);
    const int grid_h = rows * cell_h_;
    grid_ = {grid_x, grid_area_.y + 18 * s + (full_h - grid_h), grid_w, grid_h};
    gutter_ = {grid_x - gutter_w - 2 * s, grid_.y, gutter_w, grid_.h};
    minimap_ = {grid_area_.x + grid_area_.w - mini_w - 6 * s, grid_area_.y + 6 * s, mini_w, grid_area_.h - 12 * s};
    // The 3D view: the area left of the minimap, at the game's 4:3 shape.
    {
        const int w = std::max(1, minimap_.x - grid_area_.x - 12 * s);
        const int h = std::max(1, grid_area_.h - 24 * s);
        const int vw = std::min(w, h * 4 / 3), vh = std::min(h, vw * 3 / 4);
        view3d_rect_ = {grid_area_.x + 6 * s + (w - vw) / 2, grid_area_.y + 18 * s, vw, vh};
    }
}

UiRect EditorView::cell_rect(std::size_t row, std::size_t lane) const {
    const long rel = long(row) - long(scroll_row_);
    return {grid_.x + int(lane) * cell_w_, grid_.y + grid_.h - int(rel + 1) * cell_h_, cell_w_, cell_h_};
}

bool EditorView::cell_at(float x, float y, CellPos& out) const {
    if (view3d_) return cell_at3d(x, y, out);
    if (!grid_.contains(int(x), int(y)) || cell_w_ <= 0 || cell_h_ <= 0) return false;
    const int lane = (int(x) - grid_.x) / cell_w_;
    const int rel = (grid_.y + grid_.h - 1 - int(y)) / cell_h_;
    out = {scroll_row_ + std::size_t(std::max(0, rel)), std::size_t(std::clamp(lane, 0, int(kRoadLanes) - 1))};
    return true;
}

// ------------------------------------------------------------------- edits

CellRect EditorView::target_rect() const {
    if (has_selection_) return selection_;
    return {cursor_.row, cursor_.lane, 1, 1};
}

void EditorView::apply_at_cursor(const CellBrush& b, const std::string& label) {
    const CellRect r = target_rect();
    doc_.begin_group(label);
    doc_.fill(r, b);
    doc_.end_group();
}

void EditorView::move_cursor(long drow, long dlane, bool extend) {
    if (extend && !has_selection_) anchor_ = cursor_;
    const long max_row = long(std::max<std::size_t>(1, doc_.rows())) - 1;
    const long r = std::clamp(long(cursor_.row) + drow, 0L, max_row);
    const long l = std::clamp(long(cursor_.lane) + dlane, 0L, long(kRoadLanes) - 1);
    cursor_ = {std::size_t(r), std::size_t(l)};
    if (view3d_) follow_cursor3d();
    if (extend) {
        set_selection(CellRect::span(anchor_, cursor_));
    } else {
        has_selection_ = false;
        anchor_ = cursor_;
    }
    const std::uint8_t e = editable_palette_entry(doc_.cell(cursor_.row, cursor_.lane));
    if (e != kNoPaletteEntry && e != 0) palette_index_ = e;
    ensure_cursor_visible();
}

void EditorView::nudge_config(Field field, int delta) {
    LevelConfig c = doc_.road().config;
    auto step = [&](std::uint16_t& v, int lo, int hi) { v = std::uint16_t(std::clamp(int(v) + delta, lo, hi)); };
    if (field == Field::Gravity) step(c.gravity, kEditorGravityMin, kEditorGravityMax);
    if (field == Field::Fuel) step(c.fuel_distance, kEditorFuelMin, kEditorFuelMax);
    if (field == Field::Oxygen) step(c.oxygen_time, kEditorOxygenMin, kEditorOxygenMax);
    doc_.set_config(c);
}

void EditorView::nudge_channel(std::uint8_t entry, int channel, int delta) {
    if (entry >= kRoadsPaletteColorCount) return;
    VgaColor c = doc_.road().palette[entry];
    std::uint8_t* ch = channel == 0 ? &c.red : channel == 1 ? &c.green : &c.blue;
    *ch = std::uint8_t(std::clamp(int(*ch) + delta, 0, 63));
    doc_.set_palette_entry(entry, c, derive_now());
}

void EditorView::pick(CellPos p) {
    const std::uint16_t w = doc_.cell(p.row, p.lane);
    brush_ = CellBrush::word(w);
    brush_.erase = false;
    brush_.set_roof = decode_cell(w).structure != 0;
    set_status("Picked " + describe_cell(w));
}

void EditorView::commit_field() {
    if (field_ == Field::None) return;
    if (field_ == Field::Name) {
        doc_.set_name(field_text_);
    } else if (!field_text_.empty()) {
        const long v = std::clamp(std::strtol(field_text_.c_str(), nullptr, 10), 0L, 65535L);
        if (field_ == Field::Gravity) doc_.set_gravity(std::uint16_t(v));
        if (field_ == Field::Fuel) doc_.set_fuel_distance(std::uint16_t(v));
        if (field_ == Field::Oxygen) doc_.set_oxygen_time(std::uint16_t(v));
        if (field_ == Field::Rows) {
            const long rows = std::strtol(field_text_.c_str(), nullptr, 10);
            field_ = Field::None;
            field_text_.clear();
            if (rows > 0) request_rows(std::size_t(rows));
            return;
        }
    }
    field_ = Field::None;
    field_text_.clear();
}

void EditorView::minimap_scroll(float y) {
    if (minimap_.h <= 2 || doc_.rows() == 0) return;
    const double ppr = std::min(double(minimap_.h - 2) / double(doc_.rows()), double(2 * s_));
    const double k = std::max(0.0, double(minimap_.y + minimap_.h - 1) - double(y)) / ppr;
    const std::size_t row = std::min(doc_.rows(), std::size_t(k));
    if (view3d_) {
        // In 3D the minimap drives the camera.
        camera_row_ = std::clamp(double(row), 0.0, double(std::max<std::size_t>(1, doc_.rows())));
        scroll_row_ = row;
        return;
    }
    const std::size_t vis = visible_rows();
    scroll_to_row(row > vis / 2 ? row - vis / 2 : 0);
}

// ------------------------------------------------------------------- input

EditorCommand EditorView::handle(const EditorInput& in) {
    using K = EditorInput::Kind;
    switch (in.kind) {
    case K::Key: return on_key(in);
    case K::Text:
        if (field_ == Field::Name) {
            // Forty characters the font can show.
            field_text_ += UiCanvas::typed(in.text);
            field_text_.resize(UiCanvas::offset(field_text_, 40));
        } else if (field_ != Field::None) {
            for (const char c : in.text) {
                if (c >= '0' && c <= '9' && field_text_.size() < 5) field_text_ += c;
            }
        }
        return {};
    case K::PointerDown: return on_pointer_down(in);
    case K::PointerMotion: on_pointer_motion(in); return {};
    case K::PointerUp: return on_pointer_up(in);
    case K::PointerCancel: on_pointer_cancel(); return {};
    case K::Wheel: {
        const int steps = int(std::lround(in.wheel_y));
        if (touch_ && right_.contains(int(in.x), int(in.y))) {
            // Two fingers on the side panel move its page (a row a step).
            panel_scroll_ -= steps * row_pixels();
            clamp_panel_scroll();
            return {};
        }
        if (view3d_ && grid_area_.contains(int(in.x), int(in.y))) {
            // Wheel up drives forward along the road, as in 2D.
            const double max_row = double(std::max<std::size_t>(1, doc_.rows()));
            camera_row_ = std::clamp(camera_row_ + double(steps), 0.0, max_row);
            scroll_row_ = std::size_t(std::max(0.0, camera_row_));
            return {};
        }
        if (in.ctrl && grid_area_.contains(int(in.x), int(in.y))) {
            set_zoom(zoom_ + (steps > 0 ? 1 : steps < 0 ? -1 : 0));
        } else if (grid_area_.contains(int(in.x), int(in.y))) {
            const long delta = long(steps) * std::max<long>(1, long(visible_rows()) / 8);
            scroll_to_row(std::size_t(std::max(0L, long(scroll_row_) + delta)));
        }
        return {};
    }
    }
    return {};
}

EditorCommand EditorView::on_key(const EditorInput& in) {
    using Key = EditorInput::Key;
    EditorCommand cmd;
    if (pending_rows_) {
        // The shorten-the-map question: Enter applies, Esc keeps the rows.
        if (in.key == Key::Enter) apply_rows(pending_rows_);
        if (in.key == Key::Enter || in.key == Key::Escape) pending_rows_ = 0;
        return cmd;
    }
    if (field_ != Field::None) {
        if (in.key == Key::Enter || in.key == Key::Tab) {
            commit_field();
        } else if (in.key == Key::Escape) {
            field_ = Field::None;
        } else if (in.key == Key::Backspace) {
            UiCanvas::erase_last(field_text_);
        }
        return cmd;
    }
    if (drag_ != Drag::None) return cmd;
    const CellRect target = target_rect();
    switch (in.key) {
    case Key::Up: move_cursor(in.ctrl ? 10 : 1, 0, in.shift); return cmd;
    case Key::Down: move_cursor(in.ctrl ? -10 : -1, 0, in.shift); return cmd;
    case Key::Left: move_cursor(0, -1, in.shift); return cmd;
    case Key::Right: move_cursor(0, 1, in.shift); return cmd;
    case Key::PageUp: move_cursor(long(visible_rows()) - 1, 0, in.shift); return cmd;
    case Key::PageDown: move_cursor(-(long(visible_rows()) - 1), 0, in.shift); return cmd;
    case Key::Home: move_cursor(-long(cursor_.row), 0, in.shift); return cmd;
    case Key::End: move_cursor(long(doc_.stage_length()) - 1 - long(cursor_.row), 0, in.shift); return cmd;
    case Key::Insert: run_edit(Action::InsertRows); return cmd;
    case Key::Delete: run_edit(Action::DeleteRows); return cmd;
    case Key::Backspace: run_edit(Action::Clear); return cmd;
    case Key::Enter:
    case Key::F5:
        cmd.kind = EditorCommand::Kind::Playtest;
        cmd.row = in.shift ? cursor_.row : 0;
        return cmd;
    case Key::Escape:
        if (has_selection_) has_selection_ = false;
        else cmd.kind = EditorCommand::Kind::Quit;
        return cmd;
    case Key::Tab: tool_ = Tool((int(tool_) + 1) % 5); return cmd;
    case Key::F1: show_structures = !show_structures; return cmd;
    case Key::F2: show_grid = !show_grid; return cmd;
    case Key::F3: show_specials = !show_specials; return cmd;
    case Key::F4: show_row_numbers = !show_row_numbers; return cmd;
    case Key::F6: cmd.kind = EditorCommand::Kind::Preview3D; return cmd;
    case Key::F7: set_view3d(!view3d_); return cmd;
    case Key::F8:
        if (!issues_.empty()) {
            issue_cursor_ = (issue_cursor_ + 1) % issues_.size();
            set_cursor({issues_[issue_cursor_].row, issues_[issue_cursor_].lane});
        }
        return cmd;
    case Key::F10: cmd.kind = EditorCommand::Kind::Save; return cmd;
    default: break;
    }
    if (in.key != Key::Char) return cmd;
    const char c = in.ch;
    if (in.ctrl) {
        switch (c) {
        case 'z':
            if (in.shift) redo_step();
            else undo_step();
            return cmd;
        case 'y':
            redo_step();
            return cmd;
        case 'c': run_edit(Action::Copy); return cmd;
        case 'x': run_edit(Action::Cut); return cmd;
        case 'v':
            if (in.shift) {
                if (doc_.paste_clipboard(target.row, target.lane, true)) {
                    const CellBlock& b = doc_.clipboard();
                    set_selection({target.row, target.lane, b.rows, std::min(b.lanes, kRoadLanes - target.lane)});
                    set_status("Pasted, empty cells left out");
                }
            } else {
                run_edit(Action::Paste);
            }
            return cmd;
        case 'd': run_edit(Action::Duplicate); return cmd;
        case 'a': run_edit(Action::SelectAll); return cmd;
        case 'f': doc_.fill(target, brush_); return cmd;
        case 's': cmd.kind = EditorCommand::Kind::Save; return cmd;
        default: break;
        }
    }
    if ((in.ctrl || in.alt) && (c == 'r' || c == 'g' || c == 'b')) {
        // editor.c: Ctrl+R/G/B decrement, Alt+R/G/B increment the palette
        // entry of the cell under the cursor, wrapping at 6 bits (& 63).
        const std::uint8_t e = editable_palette_entry(doc_.cell(cursor_.row, cursor_.lane));
        if (e == kNoPaletteEntry || e == 0) {
            set_status(e == 0 ? "No deck here" : "Effect colours are fixed", true);
            return cmd;
        }
        VgaColor col = doc_.road().palette[e];
        std::uint8_t& ch = c == 'r' ? col.red : c == 'g' ? col.green : col.blue;
        ch = std::uint8_t((ch + (in.alt ? 1 : -1)) & 63);
        doc_.set_palette_entry(e, col, true);
        palette_index_ = e;
        return cmd;
    }
    if (in.ctrl || in.alt) return cmd;
    // Original editor keys.
    if (c >= '1' && c <= '6') {
        CellBrush b;
        b.set_structure = true;
        b.structure = CellStructure(c - '1');
        apply_at_cursor(b, "structure");
        return cmd;
    }
    if (c == ' ' && in.shift) {
        CellBrush b;
        b.set_roof = true;
        b.roof = 0;
        apply_at_cursor(b, "clear top");
        return cmd;
    }
    if (in.shift) {
        // Keys arrive unshifted: '=' is '+', '[' is '{', ']' is '}', '8' is '*'.
        switch (c) {
        case '=': nudge_config(Field::Gravity, 1); return cmd;
        case '[': nudge_config(Field::Oxygen, -1); return cmd;
        case ']': nudge_config(Field::Oxygen, 1); return cmd;
        case '8': default_colours(); return cmd;
        case 'z': set_zoom(zoom_ - 1); return cmd;
        default: break;
        }
        const char upper = (c >= 'a' && c <= 'z') ? char(c - 'a' + 'A') : c == ';' ? ':' : c;
        const int roof = roof_colour_for_key(upper);
        if (roof > 0) {
            CellBrush b;
            b.set_roof = true;
            b.roof = std::uint8_t(roof);
            apply_at_cursor(b, "top colour");
        }
        return cmd;
    }
    switch (c) {
    case '+':
    case '=': nudge_config(Field::Gravity, 1); return cmd;
    case '-': nudge_config(Field::Gravity, -1); return cmd;
    case '[': nudge_config(Field::Fuel, -1); return cmd;
    case ']': nudge_config(Field::Fuel, 1); return cmd;
    case '{': nudge_config(Field::Oxygen, -1); return cmd;
    case '}': nudge_config(Field::Oxygen, 1); return cmd;
    case '*': default_colours(); return cmd;
    case '/': revert_colours(); return cmd;
    case 'b': tool_ = Tool::Paint; return cmd;
    case 'm': tool_ = Tool::Select; return cmd;
    case 'u': tool_ = Tool::Fill; return cmd;
    case 'i': tool_ = Tool::Pick; return cmd;
    case 'x': tool_ = Tool::Erase; return cmd;
    case 'z': set_zoom(zoom_ + 1); return cmd;
    case 'c': {
        const std::size_t vis = visible_rows();
        scroll_to_row(cursor_.row > vis / 2 ? cursor_.row - vis / 2 : 0);
        return cmd;
    }
    default: break;
    }
    const int slab = slab_colour_for_key(c);
    if (slab >= 0) {
        CellBrush b;
        b.set_slab = true;
        b.slab = std::uint8_t(slab);
        apply_at_cursor(b, "deck colour");
    }
    return cmd;
}

EditorCommand EditorView::activate(const Hit& h, const EditorInput& in) {
    EditorCommand cmd;
    auto paint_tool = [&] {
        if (tool_ == Tool::Erase || tool_ == Tool::Pick) tool_ = Tool::Paint;
    };
    switch (h.action) {
    case Action::Tool: tool_ = Tool(h.arg.number); break;
    case Action::Structure:
        brush_.erase = false;
        brush_.set_structure = true;
        brush_.structure = CellStructure(h.arg.number);
        paint_tool();
        break;
    case Action::BrushStructureToggle: brush_.set_structure = !brush_.set_structure; break;
    case Action::DeckColour:
    case Action::Special:
        brush_.erase = false;
        brush_.set_slab = true;
        brush_.slab = std::uint8_t(h.arg.number);
        paint_tool();
        if (!is_special_colour(std::uint8_t(h.arg.number)) && h.arg.number != 0) {
            palette_index_ = std::uint8_t(h.arg.number);
        }
        break;
    case Action::BrushDeckToggle: brush_.set_slab = !brush_.set_slab; break;
    case Action::TopColour:
        brush_.erase = false;
        brush_.set_roof = true;
        brush_.roof = std::uint8_t(h.arg.number);
        paint_tool();
        break;
    case Action::BrushTopToggle: brush_.set_roof = !brush_.set_roof; break;
    case Action::PaletteEntry: palette_index_ = std::uint8_t(h.arg.number); break;
    case Action::ChannelMinus: nudge_channel(palette_index_, h.arg.number, in.shift ? -8 : -1); break;
    case Action::ChannelPlus: nudge_channel(palette_index_, h.arg.number, in.shift ? 8 : 1); break;
    case Action::ChannelBar: {
        const int v = std::clamp((int(in.x) - h.rect.x) * 64 / std::max(1, h.rect.w), 0, 63);
        VgaColor c = doc_.road().palette[palette_index_];
        (h.arg.number == 0 ? c.red : h.arg.number == 1 ? c.green : c.blue) = std::uint8_t(v);
        doc_.set_palette_entry(palette_index_, c, derive_now());
        drag_ = Drag::Channel;
        drag_channel_ = h.arg.number;
        break;
    }
    case Action::DeriveToggle:
        derive_shades = !derive_shades;
        set_status(derive_shades ? "Shades follow their colour" : "Shades stay as they are");
        break;
    case Action::DeriveAll:
        doc_.rederive_all_shades();
        set_status("Shades updated");
        break;
    case Action::PaletteRestore: revert_colours(); break;
    case Action::PaletteDefault: default_colours(); break;
    case Action::PaletteTab: palette_advanced_ = h.arg.number != 0; break;
    case Action::ConfigMinus:
        if (h.arg.field == Field::Rows) {
            request_rows(doc_.rows() > std::size_t(in.shift ? 10 : 1) ? doc_.rows() - (in.shift ? 10 : 1) : 1);
        } else {
            nudge_config(h.arg.field, in.shift ? -10 : -1);
        }
        break;
    case Action::ConfigPlus:
        if (h.arg.field == Field::Rows) request_rows(doc_.rows() + (in.shift ? 10 : 1));
        else nudge_config(h.arg.field, in.shift ? 10 : 1);
        break;
    case Action::ConfigEdit: {
        field_ = h.arg.field;
        const LevelConfig& c = doc_.road().config;
        field_text_ = std::to_string(field_ == Field::Gravity  ? c.gravity
                                     : field_ == Field::Fuel   ? c.fuel_distance
                                     : field_ == Field::Oxygen ? c.oxygen_time
                                                               : doc_.rows());
        break;
    }
    case Action::RowsApply:
        if (pending_rows_) apply_rows(pending_rows_);
        pending_rows_ = 0;
        break;
    case Action::RowsCancel: pending_rows_ = 0; break;
    case Action::NameEdit:
        field_ = Field::Name;
        field_text_ = doc_.road().name;
        break;
    case Action::Overlay:
        switch (h.arg.overlay) {
        case Overlay::Grid: show_grid = !show_grid; break;
        case Overlay::RowNumbers: show_row_numbers = !show_row_numbers; break;
        case Overlay::Specials: show_specials = !show_specials; break;
        case Overlay::Structures: show_structures = !show_structures; break;
        }
        break;
    case Action::View3D: set_view3d(!view3d_); break;
    case Action::Command:
        cmd.kind = h.arg.command;
        cmd.row = cmd.kind == EditorCommand::Kind::Playtest && in.shift ? cursor_.row : 0;
        break;
    case Action::Undo:
        undo_step();
        break;
    case Action::Redo:
        redo_step();
        break;
    case Action::Issue:
        if (!issues_.empty()) {
            issue_cursor_ = std::size_t(h.arg.number) % issues_.size();
            set_cursor({issues_[issue_cursor_].row, issues_[issue_cursor_].lane});
        }
        break;
    case Action::ZoomIn: set_zoom(zoom_ + 1); break;
    case Action::ZoomOut: set_zoom(zoom_ - 1); break;
    case Action::PlayHere:
        cmd.kind = EditorCommand::Kind::Playtest;
        cmd.row = cursor_.row;
        break;
    case Action::PanelTab: set_panel(Panel(h.arg.number)); break;
    case Action::SelectAll:
    case Action::Deselect:
    case Action::Copy:
    case Action::Cut:
    case Action::Paste:
    case Action::Duplicate:
    case Action::InsertRows:
    case Action::DeleteRows:
    case Action::Clear: run_edit(h.action); break;
    case Action::FieldDone: break;  // the press itself committed the field
    case Action::None: break;
    }
    return cmd;
}

void EditorView::run_edit(Action a) {
    const CellRect target = target_rect();
    switch (a) {
    case Action::SelectAll: set_selection(CellRect::whole_rows(0, doc_.rows())); break;
    case Action::Deselect: has_selection_ = false; break;
    case Action::Copy:
        doc_.copy_to_clipboard(target);
        set_status("Copied " + std::to_string(target.rows) + " x " + std::to_string(target.lanes));
        break;
    case Action::Cut:
        doc_.cut(target);
        set_status("Cut " + std::to_string(target.rows) + " x " + std::to_string(target.lanes));
        break;
    case Action::Paste:
        if (doc_.paste_clipboard(target.row, target.lane, false)) {
            const CellBlock& b = doc_.clipboard();
            set_selection({target.row, target.lane, b.rows, std::min(b.lanes, kRoadLanes - target.lane)});
            set_status("Pasted");
        }
        break;
    case Action::Duplicate:
        if (doc_.duplicate_rows(target.row, target.rows)) {
            set_selection({target.row + target.rows, target.lane, target.rows, target.lanes});
            set_status("Repeated " + counted(target.rows, "row", "rows"));
        }
        break;
    case Action::InsertRows: {
        const std::size_t n = has_selection_ ? target.rows : 1;
        if (doc_.insert_rows(target.row, n)) {
            set_status("Inserted " + counted(n, "row", "rows"));
        }
        break;
    }
    case Action::DeleteRows: {
        const std::size_t n = has_selection_ ? target.rows : 1;
        if (doc_.rows() <= n) {
            set_status("A map needs at least one row", true);
        } else if (doc_.delete_rows(target.row, n)) {
            set_status("Deleted " + counted(n, "row", "rows"));
            has_selection_ = false;
            set_cursor(cursor_);
        }
        break;
    }
    case Action::Clear: doc_.clear(target); break;
    default: break;
    }
}

EditorCommand EditorView::on_pointer_down(const EditorInput& in) {
    pointer_x_ = in.x;
    pointer_y_ = in.y;
    if (field_ != Field::None) commit_field();
    if (drag_ != Drag::None) return {};
    if (pending_rows_) {
        // Only the question's buttons; anywhere else keeps the rows.
        for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
            if ((it->action == Action::RowsApply || it->action == Action::RowsCancel) &&
                it->rect.contains(int(in.x), int(in.y))) {
                return activate(*it, in);
            }
        }
        pending_rows_ = 0;
        return {};
    }
    if (touch_ && panel_body_.contains(int(in.x), int(in.y))) {
        // A finger on the panel's page may be a tap or a scroll: wait for
        // the lift (a colour bar's slider follows the finger at once).
        for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
            if (it->rect.contains(int(in.x), int(in.y)) && it->action == Action::ChannelBar) {
                return activate(*it, in);
            }
        }
        panel_press_ = true;
        panel_dragging_ = false;
        panel_press_x_ = in.x;
        panel_press_y_ = in.y;
        panel_scroll_origin_ = panel_scroll_;
        return {};
    }
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
        if (it->rect.contains(int(in.x), int(in.y))) return activate(*it, in);
    }
    if (minimap_.contains(int(in.x), int(in.y))) {
        drag_ = Drag::Minimap;
        minimap_scroll(in.y);
        return {};
    }
    if (in.button == 2 && view3d_ && view3d_rect_.contains(int(in.x), int(in.y))) {
        // Middle drag in 3D: pull the road toward you to drive forward.
        drag_ = Drag::Pan;
        pan_origin_y_ = in.y;
        pan_origin_camera_ = camera_row_;
        return {};
    }
    CellPos p;
    if (!cell_at(in.x, in.y, p)) return {};
    if (in.button == 2) {
        drag_ = Drag::Pan;
        pan_origin_y_ = in.y;
        pan_origin_row_ = scroll_row_;
        return {};
    }
    if (in.button == 3) {
        if (p.row < doc_.rows()) pick(p);
        return {};
    }
    // Paint and Fill may reach past the end (the map grows); the others clamp.
    if (p.row >= doc_.rows() && (tool_ == Tool::Select || tool_ == Tool::Pick)) p.row = doc_.rows() - 1;
    cursor_ = {std::min(p.row, doc_.rows() ? doc_.rows() - 1 : 0), p.lane};
    drag_last_ = p;
    switch (tool_) {
    case Tool::Paint:
    case Tool::Erase: {
        doc_.begin_group(tool_ == Tool::Paint ? "paint" : "erase");
        if (p.row >= doc_.rows()) doc_.resize_rows(p.row + 1);
        CellBrush b = brush_;
        if (tool_ == Tool::Erase) b.erase = true;
        doc_.paint(p.row, p.lane, b);
        drag_ = Drag::Paint;
        break;
    }
    case Tool::Select:
        if (in.shift && has_selection_) {
            set_selection(CellRect::span(anchor_, p));
        } else {
            anchor_ = p;
            set_selection(CellRect::span(p, p));
        }
        drag_ = Drag::Select;
        break;
    case Tool::Fill:
        anchor_ = p;
        set_selection(CellRect::span(p, p));
        drag_ = Drag::Fill;
        break;
    case Tool::Pick:
        pick(p);
        tool_ = Tool::Paint;
        break;
    }
    return {};
}

void EditorView::on_pointer_motion(const EditorInput& in) {
    pointer_x_ = in.x;
    pointer_y_ = in.y;
    if (panel_press_) {
        const float dy = in.y - panel_press_y_;
        if (!panel_dragging_ && std::fabs(dy) > float(std::max(4, touch_row() / 6))) panel_dragging_ = true;
        if (panel_dragging_) {
            panel_scroll_ = panel_scroll_origin_ - int(dy);
            clamp_panel_scroll();
        }
        return;
    }
    CellPos p;
    // A finger has no hover: the cell under it is the cursor.
    hover_valid_ = !touch_ && cell_at(in.x, in.y, p);
    if (hover_valid_) hover_ = p;
    switch (drag_) {
    case Drag::None: return;
    case Drag::Minimap: minimap_scroll(in.y); return;
    case Drag::Pan: {
        if (view3d_) {
            // A view's height of drag is about eight rows.
            const double rows = double(in.y - pan_origin_y_) * 8.0 / double(std::max(1, view3d_rect_.h));
            camera_row_ = std::clamp(pan_origin_camera_ + rows, 0.0,
                                     double(std::max<std::size_t>(1, doc_.rows())));
            scroll_row_ = std::size_t(std::max(0.0, camera_row_));
            return;
        }
        const long rows = long(std::lround((in.y - pan_origin_y_) / float(std::max(1, cell_h_))));
        scroll_to_row(std::size_t(std::max(0L, long(pan_origin_row_) + rows)));
        return;
    }
    case Drag::Channel:
        for (const auto& h : hits_) {
            if (h.action == Action::ChannelBar && h.arg.number == drag_channel_) {
                const int v = std::clamp((int(in.x) - h.rect.x) * 64 / std::max(1, h.rect.w), 0, 63);
                VgaColor c = doc_.road().palette[palette_index_];
                (drag_channel_ == 0 ? c.red : drag_channel_ == 1 ? c.green : c.blue) = std::uint8_t(v);
                doc_.set_palette_entry(palette_index_, c, derive_now());
            }
        }
        return;
    default: break;
    }
    if (!hover_valid_) {
        // Clamp drags that leave the grid to its edge.
        const float cx = std::clamp(in.x, float(grid_.x), float(grid_.x + grid_.w - 1));
        const float cy = std::clamp(in.y, float(grid_.y), float(grid_.y + grid_.h - 1));
        if (!cell_at(cx, cy, p)) return;
    }
    if (drag_ == Drag::Paint) {
        CellBrush b = brush_;
        if (tool_ == Tool::Erase) b.erase = true;
        // Walk the cells between the last and the current pointer cell.
        const long r0 = long(drag_last_.row), l0 = long(drag_last_.lane);
        const long r1 = long(p.row), l1 = long(p.lane);
        const long n = std::max(std::labs(r1 - r0), std::labs(l1 - l0));
        for (long i = 1; i <= n; ++i) {
            const long r = r0 + (r1 - r0) * i / n;
            const long l = l0 + (l1 - l0) * i / n;
            if (std::size_t(r) >= doc_.rows()) doc_.resize_rows(std::size_t(r) + 1);
            doc_.paint(std::size_t(r), std::size_t(l), b);
        }
        drag_last_ = p;
        cursor_ = {std::min(p.row, doc_.rows() - 1), p.lane};
    } else if (drag_ == Drag::Select || drag_ == Drag::Fill) {
        if (drag_ == Drag::Select && p.row >= doc_.rows()) p.row = doc_.rows() - 1;
        set_selection(CellRect::span(anchor_, p));
        cursor_ = {std::min(p.row, doc_.rows() - 1), p.lane};
    }
    // Auto-scroll while dragging near the grid's top or bottom edge.
    if (in.y < float(grid_.y + cell_h_)) scroll_to_row(scroll_row_ + 1);
    if (in.y > float(grid_.y + grid_.h - cell_h_) && scroll_row_ > 0) scroll_to_row(scroll_row_ - 1);
}

EditorCommand EditorView::on_pointer_up(const EditorInput& in) {
    if (panel_press_) {
        const bool tap = !panel_dragging_;
        panel_press_ = panel_dragging_ = false;
        if (touch_) pointer_x_ = pointer_y_ = -1;
        if (!tap) return {};
        for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
            if (it->rect.contains(int(panel_press_x_), int(panel_press_y_))) return activate(*it, in);
        }
        return {};
    }
    const Drag was = drag_;
    if (was == Drag::Paint || was == Drag::Select || was == Drag::Fill) on_pointer_motion(in);
    switch (was) {
    case Drag::Paint: doc_.end_group(); break;
    case Drag::Fill: {
        const CellRect r = selection_;
        doc_.begin_group("fill");
        if (r.row + r.rows > doc_.rows()) doc_.resize_rows(r.row + r.rows);
        const std::size_t n = doc_.fill(r, brush_);
        doc_.end_group();
        set_status("Filled " + counted(n, "cell", "cells"));
        break;
    }
    default: break;
    }
    drag_ = Drag::None;
    if (touch_) pointer_x_ = pointer_y_ = -1;  // nothing stays lit under a lifted finger
    return {};
}

void EditorView::on_pointer_cancel() {
    // A second finger: the first one's press began a scroll or a pinch, not
    // an edit. Whatever it started goes, as if it never landed.
    switch (drag_) {
    case Drag::Paint: doc_.cancel_group(); break;
    case Drag::Select:
    case Drag::Fill: has_selection_ = false; break;
    default: break;
    }
    drag_ = Drag::None;
    panel_press_ = panel_dragging_ = false;
    pointer_x_ = pointer_y_ = -1;
}

int EditorView::touch_row() const { return std::max(12 * s_, touch_target_ * 2 / 3); }

void EditorView::clamp_panel_scroll() {
    panel_scroll_ = std::clamp(panel_scroll_, 0, std::max(0, panel_content_h_ - panel_body_.h));
}

// ------------------------------------------------------------------ drawing

Rgba EditorView::pal(std::uint8_t index) const {
    const Rgb8 c = palette_rgb(doc_.road().palette, index);
    return {c.r, c.g, c.b, 255};
}

int EditorView::button(UiCanvas& cv, UiRect r, const std::string& label, bool active, Action a, HitArg arg,
                       bool enabled) {
    const bool hot = enabled && r.contains(int(pointer_x_), int(pointer_y_));
    cv.fill(r, active ? mix(kButtonHot, kAccent, 70) : hot ? kButtonHot : kButton);
    if (active) cv.frame(r, kAccent, 1);
    const int tw = UiCanvas::text_width(label, s_);
    cv.text_clipped(r.x + std::max(2 * s_, (r.w - tw) / 2), r.y + (r.h - 8 * s_) / 2, label,
                    enabled ? (active ? kText : kDim) : kFaint, s_, r.w - 2 * s_);
    if (enabled) hit(r, a, arg);
    return r.w;
}

void EditorView::refresh_validation(double t) {
    if (issues_revision_ == doc_.revision()) return;
    if (issues_time_ > -1e8 && t >= issues_time_ && t - issues_time_ < 0.3) return;
    issues_ = doc_.validate();
    std::stable_sort(issues_.begin(), issues_.end(), [](const RoadIssue& a, const RoadIssue& b) {
        return a.severity == RoadIssue::Severity::Error && b.severity != RoadIssue::Severity::Error;
    });
    issues_revision_ = doc_.revision();
    issues_time_ = t;
    if (issue_cursor_ >= issues_.size()) issue_cursor_ = 0;
}

void EditorView::draw(UiCanvas& cv, double t) {
    now_ = t;
    layout(cv.width(), cv.height());
    hits_.clear();
    field_rect_ = {};
    refresh_validation(t);
    if (touch_) {
        draw_touch(cv, t);
        draw_rows_confirm(cv);
        return;
    }
    cv.vertical_gradient({0, 0, cv.width(), cv.height()}, kBgTop, kBgBottom);
    if (view3d_) {
        // The shell draws the road here through the game's renderer.
        cv.fill(view3d_rect_, rgb(0x000000));
        cv.frame({view3d_rect_.x - 1, view3d_rect_.y - 1, view3d_rect_.w + 2, view3d_rect_.h + 2},
                 with_alpha(kAccent, 90), 1);
        const int s = s_;
        cv.text_clipped(view3d_rect_.x, view3d_rect_.y - 12 * s,
                        "Row " + std::to_string(std::lround(std::max(0.0, camera_row_))) +
                            " - the wheel scrolls",
                        kDim, s, view3d_rect_.w);
    } else {
        draw_grid(cv, t);
    }
    draw_minimap(cv);
    draw_tools(cv);
    draw_right(cv, t);
    draw_top_bar(cv, t);
    draw_status(cv, t);
    draw_rows_confirm(cv);
}

void EditorView::request_rows(std::size_t rows) {
    rows = std::clamp<std::size_t>(rows, 1, kMaxEditorRows);
    if (rows == doc_.rows()) return;
    if (rows < doc_.stage_length()) {
        pending_rows_ = rows;  // asks first (draw_rows_confirm)
        return;
    }
    apply_rows(rows);
}

void EditorView::apply_rows(std::size_t rows) {
    const std::size_t before = doc_.rows();
    if (!doc_.resize_rows(rows)) return;
    cursor_.row = std::min(cursor_.row, doc_.rows() - 1);
    if (hover_.row >= doc_.rows()) hover_valid_ = false;
    if (has_selection_ && selection_.row >= doc_.rows()) has_selection_ = false;
    set_status("The map has " + counted(doc_.rows(), "row", "rows") + " (was " + std::to_string(before) + ")");
}

void EditorView::draw_rows_confirm(UiCanvas& cv) {
    if (!pending_rows_) return;
    const int s = s_;
    cv.fill({0, 0, cv.width(), cv.height()}, rgb(0x000000, 130));
    const std::size_t last = doc_.stage_length();
    const std::string title = "Shorten the map to " + counted(pending_rows_, "row", "rows") + "?";
    const std::string detail = last - 1 > pending_rows_
                                   ? "Rows " + std::to_string(pending_rows_) + "-" + std::to_string(last - 1) +
                                         " will be deleted"
                                   : "Row " + std::to_string(pending_rows_) + " will be deleted";
    const int bh = std::max(13 * s, touch_ ? touch_target_ : 0);
    const int w = std::min(cv.width() - 20 * s,
                           std::max(UiCanvas::text_width(detail, s), UiCanvas::text_width(title, s)) + 24 * s);
    const int h = 40 * s + bh;
    const UiRect box{(cv.width() - w) / 2, (cv.height() - h) / 2, w, h};
    cv.fill(box, rgb(0x10122e));
    cv.frame(box, kAccent, std::max(1, s));
    cv.text_clipped(box.x + 10 * s, box.y + 9 * s, title, kText, s, w - 20 * s);
    cv.text_clipped(box.x + 10 * s, box.y + 21 * s, detail, kWarn, s, w - 20 * s);
    const int bw = std::max(UiCanvas::text_width("SHORTEN", s) + 14 * s, touch_ ? touch_target_ * 2 : 0);
    const UiRect cancel{box.x + w - 10 * s - bw, box.y + h - 8 * s - bh, bw, bh};
    const UiRect apply{cancel.x - 6 * s - bw, cancel.y, bw, bh};
    button(cv, apply, "SHORTEN", false, Action::RowsApply, 0);
    button(cv, cancel, "CANCEL", true, Action::RowsCancel, 0);
}

void EditorView::draw_top_bar(UiCanvas& cv, double) {
    const int s = s_;
    cv.fill(top_, rgb(0x000000, 150));
    cv.fill({0, top_.y + top_.h - s, top_.w, s}, with_alpha(kAccent, 90));
    // Right-aligned command buttons first, so the name can use what is left.
    struct Btn {
        const char* label;
        EditorCommand::Kind kind;
    };
    const Btn btns[] = {
        {"PLAY", EditorCommand::Kind::Playtest},
        {"SAVE", EditorCommand::Kind::Save},
    };
    int bx = top_.w - 6 * s;
    for (int i = int(sizeof(btns) / sizeof(btns[0])) - 1; i >= 0; --i) {
        const int w = UiCanvas::text_width(btns[i].label, s) + 10 * s;
        bx -= w;
        button(cv, {bx, 3 * s, w, 12 * s}, btns[i].label, false, Action::Command, btns[i].kind);
        bx -= 3 * s;
    }
    {
        // Editing in the 2D view (from above) or the 3D view (the game's): F7.
        const char* label = view3d_ ? "2D VIEW" : "3D VIEW";
        const int w = UiCanvas::text_width(label, s) + 10 * s;
        bx -= w + 3 * s;
        button(cv, {bx, 3 * s, w, 12 * s}, label, view3d_, Action::View3D, 0);
    }
    const int uw = UiCanvas::text_width("REDO", s) + 10 * s;
    bx -= uw + 6 * s;
    button(cv, {bx, 3 * s, uw, 12 * s}, "REDO", false, Action::Redo, 0, doc_.can_redo());
    bx -= uw + 3 * s;
    button(cv, {bx, 3 * s, uw, 12 * s}, "UNDO", false, Action::Undo, 0, doc_.can_undo());

    int x = 8 * s;
    x += cv.text(x, 5 * s, "SKYROADS", kAccent, s);
    x += cv.text(x + 4 * s, 5 * s, "EDITOR", kAccent2, s) + 14 * s;
    const int room = bx - 8 * s - x;
    if (room <= 0) return;
    if (field_ == Field::Name) {
        const std::string shown = field_text_ + ((int(now_ * 2) % 2) ? "_" : " ");
        const UiRect r{x - 2 * s, 3 * s, std::min(room, UiCanvas::text_width(shown, s) + 4 * s), 12 * s};
        field_rect_ = r;
        cv.fill(r, rgb(0x000000));
        cv.frame(r, kAccent, 1);
        cv.text_clipped(x, 5 * s, shown, kText, s, r.w - 2 * s);
    } else {
        const std::string name = doc_.road().name.empty() ? std::string("Untitled") : doc_.road().name;
        const std::string shown = name + (doc_.dirty() ? " *" : "");
        cv.text_clipped(x, 5 * s, shown, doc_.dirty() ? kWarn : kText, s, room);
        hit({x - 2 * s, 2 * s, std::min(room, UiCanvas::text_width(shown, s)) + 4 * s, 14 * s}, Action::NameEdit);
    }
}

void EditorView::draw_tools(UiCanvas& cv) {
    const int s = s_;
    const UiRect p = tools_;
    cv.fill(p, with_alpha(kPanel, 235));
    cv.fill({p.x + p.w - s, p.y, s, p.h}, kPanelEdge);
    int y = p.y + 4 * s;
    const int x0 = p.x + 6 * s, w = p.w - 12 * s;
    auto header = [&](const std::string& title, Action toggle, bool on) {
        cv.fill({x0 - 2 * s, y, w + 4 * s, 10 * s}, kHeader);
        cv.text(x0, y + s, title, kAccent, s);
        if (toggle != Action::None) {
            const UiRect box{x0 + w - 9 * s, y + s, 8 * s, 8 * s};
            cv.frame(box, on ? kAccent : kFaint, 1);
            if (on) cv.fill({box.x + 2 * s, box.y + 2 * s, box.w - 4 * s, box.h - 4 * s}, kAccent);
            hit({x0, y, w, 10 * s}, toggle);
        }
        y += 12 * s;
    };
    const int half = (w - 2 * s) / 2;

    header("TOOL", Action::None, false);
    const char* tool_labels[5] = {"PAINT b", "SELECT m", "FILL u", "PICK i", "ERASE x"};
    for (int i = 0; i < 5; ++i) {
        button(cv, {x0 + (i % 2) * (half + 2 * s), y + (i / 2) * 13 * s, half, 11 * s}, tool_labels[i],
               int(tool_) == i, Action::Tool, i);
    }
    y += 3 * 13 * s + 2 * s;

    header("STRUCTURE", Action::BrushStructureToggle, brush_.set_structure);
    for (std::size_t i = 0; i < kCellStructureCount; ++i) {
        structure_button(cv, {x0 + int(i % 2) * (half + 2 * s), y + int(i / 2) * 15 * s, half, 13 * s}, i, true);
    }
    y += 3 * 15 * s + 2 * s;

    auto swatches = [&](bool top) {
        const int sw = w / 8;
        for (int i = 0; i < 16; ++i) {
            const UiRect r{x0 + (i % 8) * sw, y + (i / 8) * 13 * s, sw - s, 12 * s};
            const bool active = top ? (brush_.set_roof && brush_.roof == i) : (brush_.set_slab && brush_.slab == i);
            if (!top && i == 0) {
                cv.fill(r, kGridBg);
                cv.text(r.x + (r.w - 8 * s) / 2, r.y + 2 * s, std::string(1, kGlyphHole), kFaint, s);
            } else {
                const Rgba c = pal(top && i == 0 ? kWallColour : std::uint8_t(i));
                cv.fill(r, c);
                const Rgba ink = luminance(c) > 120 ? rgb(0x000000) : rgb(0xffffff);
                char glyph = 0;
                if (top && i == 0) glyph = 'D';
                else if (is_special_colour(std::uint8_t(i))) glyph = effect_glyph(surface_effect(std::uint8_t(i)));
                if (glyph) cv.text(r.x + (r.w - 8 * s) / 2, r.y + 2 * s, std::string(1, glyph), ink, s);
            }
            if (active) cv.frame({r.x - s, r.y - s, r.w + 2 * s, r.h + 2 * s}, kText, s);
            hit(r, top ? Action::TopColour : Action::DeckColour, i);
        }
        y += 26 * s + 2 * s;
    };
    header("DECK COLOUR", Action::BrushDeckToggle, brush_.set_slab);
    swatches(false);
    header("TOP COLOUR", Action::BrushTopToggle, brush_.set_roof);
    swatches(true);

    header("EFFECTS", Action::None, false);
    for (const auto& info : special_surface_catalog()) {
        const UiRect r{x0, y, w, 10 * s};
        const bool active = brush_.set_slab && brush_.slab == info.colour;
        if (active || r.contains(int(pointer_x_), int(pointer_y_))) {
            cv.fill(r, active ? mix(kButtonHot, kAccent, 70) : kButtonHot);
        }
        const Rgba c = pal(info.colour);
        cv.fill({r.x + s, r.y + s, 12 * s, 8 * s}, c);
        cv.text(r.x + 3 * s, r.y + s, std::string(1, effect_glyph(info.effect)),
                luminance(c) > 120 ? rgb(0x000000) : rgb(0xffffff), s);
        cv.text(r.x + 16 * s, r.y + s, std::string(1, info.key), kAccent2, s);
        cv.text_clipped(r.x + 28 * s, r.y + s, info.name, active ? kText : kDim, s, r.w - 28 * s);
        hit(r, Action::Special, info.colour);
        y += 11 * s;
    }
    y += 2 * s;

    // Brush summary.
    if (y + 32 * s <= p.y + p.h) {
        header("BRUSH", Action::None, false);
        const UiRect r{x0, y, 24 * s, 16 * s};
        draw_brush_sample(cv, r);
        const std::vector<std::string> lines = brush_summary();
        for (std::size_t k = 0; k < lines.size(); ++k) {
            cv.text_clipped(r.x + r.w + 4 * s, y + (lines.size() > 1 ? int(k) * 9 * s : 4 * s), lines[k], kDim, s,
                            w - r.w - 4 * s);
        }
        y += 20 * s;
    }

    if (y + 38 * s <= p.y + p.h) {
        // What the grid shows, in the order of the keys F1 to F4 (the
        // buttons hold a word each).
        header("SHOW  F1-F4", Action::None, false);
        const char* const names[4] = {"BLOCKS", "GRID", "EFFECTS", "ROWS"};
        const bool on[4] = {show_structures, show_grid, show_specials, show_row_numbers};
        const Overlay which[4] = {Overlay::Structures, Overlay::Grid, Overlay::Specials, Overlay::RowNumbers};
        for (int i = 0; i < 4; ++i) {
            button(cv, {x0 + (i % 2) * (half + 2 * s), y + (i / 2) * 13 * s, half, 11 * s}, names[i], on[i],
                   Action::Overlay, which[i]);
        }
    }
}

// A structure of the brush: a mini cell in the road's own colours, its key
// (keyboard layout) and its name.
void EditorView::structure_button(UiCanvas& cv, UiRect r, std::size_t i, bool with_key) {
    const int s = s_;
    const auto& info = structure_catalog()[i];
    const bool active = brush_.set_structure && brush_.structure == info.type;
    const bool hot = r.contains(int(pointer_x_), int(pointer_y_));
    cv.fill(r, active ? mix(kButtonHot, kAccent, 70) : hot ? kButtonHot : kButton);
    if (active) cv.frame(r, kAccent, 1);
    // The structure in the brush's colours, as the grid shows it.
    RoadCellFields f;
    f.slab = brush_.set_slab && brush_.slab ? brush_.slab : 1;
    f.structure = std::uint8_t(i);
    f.roof = brush_.set_roof ? brush_.roof : 0;
    const UiRect icon{r.x + 2 * s, r.y + (r.h - 9 * s) / 2, 12 * s, 9 * s};
    cv.fill(icon, kGridBg);
    draw_cell_picture(cv, icon, encode_cell(f), 255, true);
    int tx = icon.x + icon.w + 2 * s;
    const int ty = r.y + (r.h - 7 * s) / 2;
    if (with_key) {
        cv.text(tx, ty, std::string(1, info.key), kAccent2, s);
        tx += 9 * s;
    }
    // The whole name where the button holds it.
    const int room = r.x + r.w - tx;
    cv.text_clipped(tx, ty, UiCanvas::text_width(info.name, s) <= room ? info.name : info.short_name,
                    active ? kText : kDim, s, room);
    hit(r, Action::Structure, int(i));
}

namespace {
// How many steps a cell stands above the road: walls and arches one, the
// double ones two (a deck, a tunnel or a gap none).
int block_steps(std::uint16_t w) {
    const RoadCellFields f = decode_cell(w);
    if (f.structure == 0 || !f.structure_valid() || f.structure_type() == CellStructure::Tunnel) return 0;
    return structure_height(f.structure_type());
}
} // namespace

// A cell from above, in its palette colours. Decks show their exposed front
// and side faces; a tunnel is a shaded tube. A wall or an arch is a raised
// block: its top in the top colour, and below it its front in the block
// colour, as tall as the block stands above the row in front of it (a step
// for a wall or an arch, two for the double ones, whose top also has a light
// rim). An arch's opening is cut into its front where that meets the road,
// and a faint stripe along its top marks the passage.
void EditorView::draw_cell(UiCanvas& cv, UiRect r, std::size_t row, std::size_t lane, std::uint16_t w,
                           std::uint8_t alpha) {
    const int s = s_;
    if (w == 0) return;
    const auto col = [&](std::uint8_t index) { return with_alpha(pal(index), alpha); };
    const RoadCellFields f = decode_cell(w);
    const int edge = std::max(1, std::min(r.h, r.w) / 7);
    if (f.slab) {
        cv.fill(r, col(f.slab));
        // Exposed faces, as the game draws them (front faces the ship).
        if (row == 0 || (doc_.cell(row - 1, lane) & 0xFu) == 0) {
            cv.fill({r.x, r.y + r.h - edge, r.w, edge}, col(std::uint8_t(f.slab + kSlabFrontBase)));
        }
        const int side = std::max(1, edge / 2);
        if (lane == 0 || (doc_.cell(row, lane - 1) & 0xFu) == 0) {
            cv.fill({r.x, r.y, side, r.h}, col(std::uint8_t(f.slab + kSlabLeftBase)));
        }
        if (lane + 1 >= kRoadLanes || (doc_.cell(row, lane + 1) & 0xFu) == 0) {
            cv.fill({r.x + r.w - side, r.y, side, r.h}, col(std::uint8_t(f.slab + kSlabRightBase)));
        }
    }
    if (!f.structure_valid() || f.unused) {
        // Words the engine rejects (T >= 6 or bits 12..15): flag them.
        cv.fill(r, with_alpha(kBad, std::uint8_t(140 * alpha / 255)));
        if (r.h >= 8 * s) cv.text(r.x + (r.w - 8 * s) / 2, r.y + (r.h - 8 * s) / 2, "?", kText, s);
        return;
    }
    SurfaceEffect fx = deck_effect(w);
    if (show_structures && f.structure) {
        const CellPaletteRoles roles = cell_palette_roles(w);
        const CellStructure st = f.structure_type();
        const int m = std::max(1, std::min(r.w, r.h) / 10);
        const UiRect in{r.x + m, r.y + m, r.w - 2 * m, r.h - 2 * m};
        const std::uint16_t below = row ? doc_.cell(row - 1, lane) : 0;
        if (st == CellStructure::Tunnel) {
            const RoadCellFields bf = decode_cell(below);
            const bool front_exposed = !(bf.structure_valid() && bf.structure_type() == CellStructure::Tunnel);
            // A tube along the road: darker flanks, a highlight down the middle.
            const int band = std::max(1, in.w / 5);
            cv.fill(in, col(kTunnelColour));
            cv.fill({in.x, in.y, band, in.h}, col(kTunnelSide3));
            cv.fill({in.x + in.w - band, in.y, band, in.h}, col(kTunnelSide3));
            cv.fill({in.x + band, in.y, std::max(1, band / 2), in.h}, col(kTunnelSide2));
            cv.fill({in.x + in.w / 2 - std::max(1, band / 4), in.y, std::max(1, band / 2), in.h},
                    with_alpha(mix(pal(kTunnelColour), rgb(0xffffff), 70), alpha));
            if (front_exposed) {
                const int ow = in.w / 2, oh = std::max(1, in.h / 3);
                cv.fill({in.x + (in.w - ow) / 2, in.y + in.h - oh, ow, oh}, col(kTunnelInside));
                cv.fill({in.x, in.y + in.h - std::max(1, edge / 2), in.w, std::max(1, edge / 2)}, col(kTunnelFront));
            }
            fx = SurfaceEffect::Normal;  // tunnel tops are plain (norm_road)
        } else {
            const int steps = structure_height(st);
            // The front shows as far as the block stands over the row in front.
            const int shown = std::max(0, steps - block_steps(below));
            const int step_h = std::max(1, in.h / 4);
            const int front_h = std::min(in.h - 1, shown * step_h);
            const UiRect top{in.x, in.y, in.w, in.h - front_h};
            cv.fill(top, col(roles.top));
            if (structure_is_open(st)) {
                const int cw = std::max(1, in.w / 3);
                cv.fill({top.x + (top.w - cw) / 2, top.y, cw, top.h},
                        with_alpha(pal(kWallInside), std::uint8_t(90 * alpha / 255)));
            }
            if (steps == 2) {
                // The double block's rim: lighter, so its top reads as higher.
                const int t = std::max(1, s);
                cv.frame({top.x, top.y, top.w, top.h}, with_alpha(mix(pal(roles.top), rgb(0xffffff), 120), alpha), t);
            }
            if (front_h > 0) {
                // The front is shaded darker than its palette colour (a lit
                // block's vertical face), so the step reads whatever the
                // road's block colours are.
                const UiRect front{in.x, top.y + top.h, in.w, front_h};
                cv.fill(front, with_alpha(mix(pal(kWallFront), rgb(0x000000), 85), alpha));
                // The top's front edge, where the block steps down.
                cv.fill({front.x, front.y, front.w, std::max(1, s / 2)},
                        with_alpha(rgb(0x000000), std::uint8_t(110 * alpha / 255)));
                if (structure_is_open(st) && block_steps(below) == 0) {
                    // The opening (0.86 of the lane, 0.37 high: most of a
                    // step), standing on the road.
                    const float a = float(front.w) * kProductTunnelOpeningHalfWidth;
                    const float b = float(step_h) * (kProductTunnelOpeningHeight / kProductHalfStructureHeight);
                    const float cx = float(front.x) + float(front.w) * 0.5f;
                    const int base = front.y + front.h;
                    for (int y = base - int(std::ceil(b)); y < base; ++y) {
                        const float dy = float(base - y) - 0.5f;
                        if (dy >= b) continue;
                        const float k = dy / b;
                        const float half = a * std::sqrt(std::max(0.0f, 1.0f - k * k));
                        const int x0 = std::max(front.x, int(std::lround(cx - half)));
                        const int x1 = std::min(front.x + front.w, int(std::lround(cx + half)));
                        if (x1 > x0) cv.fill({x0, y, x1 - x0, 1}, with_alpha(mix(pal(kWallInside), rgb(0x000000), 150), alpha));
                    }
                }
            }
            // Sides standing over a lower neighbour lane: a shaded edge.
            const int side = std::max(1, m);
            if (lane > 0 && block_steps(doc_.cell(row, lane - 1)) < steps) {
                cv.fill({in.x, in.y, side, in.h}, col(kWallLeft));
            }
            if (lane + 1 < kRoadLanes && block_steps(doc_.cell(row, lane + 1)) < steps) {
                cv.fill({in.x + in.w - side, in.y, side, in.h}, col(kWallRight));
            }
            fx = top_effect(w);
        }
    }
    if (!show_specials || fx == SurfaceEffect::Normal || alpha < 255) return;
    if (r.h >= 7 * s) {
        const int sc = std::max(1, std::min((r.h - 2) / 8, 2 * s));
        const char g = effect_glyph(fx);
        const int gx = r.x + (r.w - 8 * sc) / 2, gy = r.y + (r.h - 8 * sc) / 2;
        cv.text(gx + std::max(1, sc / 2), gy + std::max(1, sc / 2), std::string(1, g), rgb(0x000000, 160), sc);
        cv.text(gx, gy, std::string(1, g), fx == SurfaceEffect::Burning ? rgb(0xffe080) : rgb(0xffffff), sc);
    } else {
        cv.fill({r.x + r.w / 2 - s, r.y + r.h / 2 - s / 2, 2 * s, std::max(1, s)}, rgb(0xffffff, 200));
    }
}

CellPos EditorView::start_cell() {
    // Where initial_gameplay_state puts the ship, as road_cell_offset reads it.
    const GameplayState state{};
    const RoadCellResult cell = road_cell_offset(std::uint16_t(state.position.x & 0xFFFFu),
                                                 std::uint16_t(state.position.x >> 16), state.position.y);
    return {std::size_t(state.position.x >> 16), std::size_t(cell.idx / kCrossPerLane)};
}

namespace {
// A chevron pointing up (the way the ship drives in the 2D grid), filling
// `r`'s middle, with a dark edge so it reads over any colour.
void chevron(UiCanvas& cv, float cx, float cy, float size, Rgba fill) {
    const float h = size, w = size * 0.9f;
    const float tip_y = cy - h * 0.5f, base_y = cy + h * 0.5f, notch_y = cy + h * 0.18f;
    const auto half = [&](float dx, Rgba c, float grow) {
        const float xs[3] = {cx, cx + dx * (w * 0.5f + grow), cx};
        const float ys[3] = {tip_y - grow, base_y + grow, notch_y + grow};
        cv.fill_convex(xs, ys, 3, c);
    };
    const Rgba edge = rgb(0x000000, 170);
    half(-1.0f, edge, std::max(1.0f, size * 0.08f));
    half(1.0f, edge, std::max(1.0f, size * 0.08f));
    half(-1.0f, fill, 0.0f);
    half(1.0f, fill, 0.0f);
}
} // namespace

void EditorView::draw_start_marker(UiCanvas& cv) const {
    const CellPos start = start_cell();
    const std::size_t vis = visible_rows();
    if (start.row < scroll_row_ || start.row >= scroll_row_ + vis) return;
    const UiRect r = cell_rect(start.row, start.lane);
    const float size = float(std::max(4, std::min(r.h * 9 / 10, r.w * 3 / 5)));
    chevron(cv, float(r.x) + float(r.w) * 0.5f, float(r.y) + float(r.h) * 0.5f, size, rgb(0x6fff9a));
}

// "Tall arch," over "deck 10, top 12": the structure, then the colours.
std::vector<std::string> EditorView::brush_summary() const {
    if (tool_ == Tool::Erase) return {"Erase"};
    std::string colours;
    if (brush_.set_slab) colours = "deck " + std::to_string(brush_.slab);
    if (brush_.set_roof) colours += (colours.empty() ? "" : ", ") + ("top " + std::to_string(brush_.roof));
    if (!brush_.set_structure) return {colours.empty() ? "Nothing" : sentence(colours)};
    const std::string structure = sentence(structure_name(std::uint8_t(brush_.structure)));
    if (colours.empty()) return {structure};
    return {structure + ",", colours};
}

void EditorView::revert_colours() {
    doc_.set_palette(loaded_palette_, "revert colours");
    set_status("Colours as the map was opened");
}

void EditorView::default_colours() {
    doc_.set_palette(EditorDocument::blank_road(1).palette, "default colours");
    set_status("Default colours");
}

void EditorView::draw_brush_sample(UiCanvas& cv, UiRect r) const {
    cv.fill(r, kGridBg);
    if (tool_ != Tool::Erase) draw_cell_picture(cv, r, brush_.apply(0), 255, true);
    cv.frame(r, kFaint, 1);
}

// A cell as the game builds it, seen from the front and squeezed to the row's
// height (in lane widths: the deck 0.15 thick, a block 0.43 or 0.87 high, an
// arch's opening 0.86 wide and 0.37 high, the tunnel's tube 1 x 0.43 outside
// and 0.86 x 0.37 inside). The deck is a line along the bottom in its colour;
// a block stands on it, its front in the block colour with its top colour as
// a line along the top; an arch's opening is cut out of the block, the deck
// showing through; a tunnel is the tube's arc over the deck (it has no flat
// top). Rows too thin for that show flat colours.
void EditorView::draw_cell_picture(UiCanvas& cv, UiRect r, std::uint16_t w, std::uint8_t alpha,
                                   bool structures) const {
    const int s = s_;
    const auto col = [&](std::uint8_t index) { return with_alpha(pal(index), alpha); };
    const RoadCellFields f = decode_cell(w);
    if (!f.structure_valid() || f.unused) {
        // Words the engine rejects (T >= 6 or bits 12..15): flag them.
        cv.fill(r, with_alpha(kBad, std::uint8_t(140 * alpha / 255)));
        if (r.h >= 8 * s) cv.text(r.x + (r.w - 8 * s) / 2, r.y + (r.h - 8 * s) / 2, "?", kText, s);
        return;
    }
    const bool structure = structures && f.structure != 0;
    const CellPaletteRoles roles = cell_palette_roles(w);
    if (r.h < 6) {
        if (f.slab) cv.fill(r, col(f.slab));
        if (structure) {
            const int m = std::max(1, r.w / 6);
            cv.fill({r.x + m, r.y, r.w - 2 * m, r.h}, col(roles.top));
        }
        return;
    }
    // The deck is drawn thicker than its 0.15 (a fifth of the row), so the
    // road reads from above; the structures keep their proportions over it.
    const float full = kProductFullStructureHeight;
    const int top_margin = std::max(1, r.h / 8);
    const int deck_h = std::max(2, r.h / 5);
    const float v = float(r.h - top_margin - deck_h) / full;  // pixels per lane width, upwards
    const int ground = r.y + r.h - deck_h;  // the deck's top
    if (f.slab) cv.fill({r.x, ground, r.w, deck_h}, col(f.slab));

    const float cx = float(r.x) + float(r.w) * 0.5f;
    const auto span = [&](float x0, float x1, int y, Rgba c) {
        const int a = std::max(r.x, int(std::lround(x0))), b = std::min(r.x + r.w, int(std::lround(x1)));
        if (b > a) cv.fill({a, y, b - a, 1}, c);
    };
    // The half width of a half-ellipse (half width `a`, height `b`, standing
    // on the deck) at `dy` above the deck; negative above it.
    const auto ellipse = [](float a, float b, float dy) {
        if (dy >= b) return -1.0f;
        const float k = dy / b;
        return a * std::sqrt(std::max(0.0f, 1.0f - k * k));
    };
    UiRect glyph_area{r.x, r.y, r.w, ground - r.y};
    if (structure && f.structure_type() == CellStructure::Tunnel) {
        // The tube's wall is thin (0.07 lane widths): at least two pixels.
        const float wall = float(std::max(2, r.h / 10));
        const float ao = float(r.w) * 0.5f, bo = kProductTubeOuterHeight * v;
        const float ai = std::min(float(r.w) * kProductTubeInnerHalfWidth, ao - wall);
        const float bi = std::min(kProductTubeInnerHeight * v, bo - wall);
        const Rgba c = col(kTunnelColour);
        for (int y = ground - int(std::ceil(bo)); y < ground; ++y) {
            const float dy = float(ground - y) - 0.5f;
            const float ho = ellipse(ao, bo, dy);
            if (ho < 0.0f) continue;
            const float hi = ellipse(ai, bi, dy);
            if (hi < 0.0f) {
                span(cx - ho, cx + ho, y, c);
            } else {
                span(cx - ho, cx - hi, y, c);
                span(cx + hi, cx + ho, y, c);
            }
        }
        return;  // tunnel tops are plain (norm_road)
    } else if (structure) {
        const CellStructure st = f.structure_type();
        const float height = structure_height(st) == 2 ? full : kProductHalfStructureHeight;
        const int top = ground - int(std::lround(height * v));
        const int top_line = std::max(1, r.h / 8);
        const bool open = structure_is_open(st);
        const float ao = float(r.w) * kProductTunnelOpeningHalfWidth, bo = kProductTunnelOpeningHeight * v;
        for (int y = top; y < ground; ++y) {
            const Rgba c = y < top + top_line ? col(roles.top) : col(roles.front);
            const float hole = open ? ellipse(ao, bo, float(ground - y) - 0.5f) : -1.0f;
            if (hole < 0.0f) {
                span(float(r.x), float(r.x + r.w), y, c);
            } else {
                span(float(r.x), cx - hole, y, c);
                span(cx + hole, float(r.x + r.w), y, c);
            }
        }
        glyph_area = {r.x, top + top_line, r.w, ground - top - top_line};
    }

    // A special surface's mark, on the block for a top, above the deck for a deck.
    const SurfaceEffect fx = structure ? top_effect(w) : deck_effect(w);
    if (!show_specials || fx == SurfaceEffect::Normal || alpha < 255) return;
    const int sc = std::max(1, std::min(glyph_area.h / 8, 2 * s));
    if (glyph_area.h >= 7) {
        const char g = effect_glyph(fx);
        const int gx = glyph_area.x + (glyph_area.w - 8 * sc) / 2, gy = glyph_area.y + (glyph_area.h - 8 * sc) / 2;
        cv.text(gx + std::max(1, sc / 2), gy + std::max(1, sc / 2), std::string(1, g), rgb(0x000000, 160), sc);
        cv.text(gx, gy, std::string(1, g), fx == SurfaceEffect::Burning ? rgb(0xffe080) : rgb(0xffffff), sc);
    } else {
        cv.fill({glyph_area.x + glyph_area.w / 2 - s, glyph_area.y + glyph_area.h / 2, 2 * s, std::max(1, s)},
                rgb(0xffffff, 200));
    }
}

void EditorView::draw_grid(UiCanvas& cv, double t) {
    const int s = s_;
    cv.fill({grid_.x - 2 * s, grid_.y - 2 * s, grid_.w + 4 * s, grid_.h + 4 * s}, kGridBg);
    // A faint deterministic star field behind the road.
    for (int i = 0; i < 70; ++i) {
        const unsigned h = unsigned(i + 1) * 2654435761u;
        const int x = grid_.x + int(h % unsigned(std::max(1, grid_.w)));
        const int y = grid_.y + int((h >> 11) % unsigned(std::max(1, grid_.h)));
        cv.fill({x, y, s, s}, rgb(0x8088cc, std::uint8_t(40 + (h >> 24) % 90)));
    }
    const std::size_t vis = visible_rows();
    for (std::size_t k = 0; k < vis; ++k) {
        const std::size_t row = scroll_row_ + k;
        if (row >= doc_.rows()) break;
        for (std::size_t lane = 0; lane < kRoadLanes; ++lane) {
            draw_cell(cv, cell_rect(row, lane), row, lane, doc_.cell(row, lane));
        }
    }
    if (show_grid) {
        for (std::size_t l = 1; l < kRoadLanes; ++l) {
            cv.fill({grid_.x + int(l) * cell_w_, grid_.y, 1, grid_.h}, rgb(0xffffff, 26));
        }
        for (std::size_t k = 0; k <= vis; ++k) {
            const std::size_t row = scroll_row_ + k;
            if (cell_h_ < 6 * s && row % 10 != 0) continue;
            const int y = grid_.y + grid_.h - int(k) * cell_h_;
            cv.fill({grid_.x, y, grid_.w, 1}, rgb(0xffffff, row % 10 == 0 ? 60 : 18));
        }
    }
    draw_start_marker(cv);
    // End-of-road marker.
    if (doc_.rows() >= scroll_row_ && doc_.rows() < scroll_row_ + vis) {
        const UiRect r = cell_rect(doc_.rows(), 0);
        const int y = r.y + r.h;
        for (int x = grid_.x; x < grid_.x + grid_.w; x += 6 * s) cv.fill({x, y - s, 3 * s, 2 * s}, kAccent2);
        if (y - 11 * s >= grid_.y) cv.text(grid_.x + 2 * s, y - 11 * s, "END", kAccent2, s);
    }
    // Row numbers.
    cv.fill(gutter_, rgb(0x000000, 90));
    const int label_every = cell_h_ >= 12 * s ? 1 : cell_h_ >= 8 * s ? 2 : cell_h_ >= 4 * s ? 5 : 10;
    const std::size_t start_row = start_cell().row;
    for (std::size_t k = 0; k < vis; ++k) {
        const std::size_t row = scroll_row_ + k;
        const UiRect r = cell_rect(row, 0);
        if (row == cursor_.row) cv.fill({gutter_.x, r.y, gutter_.w, r.h}, with_alpha(kAccent2, 70));
        if (row == start_row) {
            // The ship's start row: "START" in place of its number, as large
            // as the column allows.
            const int scale = std::min(s, std::max(1, (gutter_.w - 4 * s) / UiCanvas::text_width("START", 1)));
            const int ty = r.y + r.h / 2 - 4 * scale;
            if (r.h >= 8 * scale && ty >= grid_.y - 4 * s && ty + 8 * scale <= grid_.y + grid_.h + 4 * s) {
                cv.text(gutter_.x + gutter_.w - UiCanvas::text_width("START", scale) - 3 * s, ty, "START",
                        rgb(0x6fff9a), scale);
                continue;
            }
        }
        if (!show_row_numbers || row % std::size_t(label_every) != 0) continue;
        const std::string n = std::to_string(row);
        const int ty = r.y + r.h / 2 - 4 * s;
        if (ty < grid_.y - 4 * s || ty + 8 * s > grid_.y + grid_.h + 4 * s) continue;
        const Rgba col = row == cursor_.row ? kText : row >= doc_.rows() ? kFaint : row % 10 == 0 ? kDim : kFaint;
        cv.text(gutter_.x + gutter_.w - UiCanvas::text_width(n, s) - 3 * s, ty, n, col, s);
    }
    // Selection with marching dashes.
    if (has_selection_) {
        const CellRect c = selection_;
        const long rel_top = long(c.row + c.rows) - long(scroll_row_);
        const long rel_bot = long(c.row) - long(scroll_row_);
        const int y0 = std::max(grid_.y, grid_.y + grid_.h - int(rel_top) * cell_h_);
        const int y1 = std::min(grid_.y + grid_.h, grid_.y + grid_.h - int(rel_bot) * cell_h_);
        const UiRect r{grid_.x + int(c.lane) * cell_w_, y0, int(c.lanes) * cell_w_, y1 - y0};
        if (r.h > 0) {
            cv.fill(r, rgb(0x3fd0ff, drag_ == Drag::Fill ? 80 : 45));
            const int phase = int(t * 12.0) % 6;
            for (int x = r.x - phase * s; x < r.x + r.w; x += 6 * s) {
                const int a = std::max(x, r.x), b = std::min(x + 3 * s, r.x + r.w);
                if (b <= a) continue;
                cv.fill({a, r.y, b - a, s}, kAccent);
                cv.fill({a, r.y + r.h - s, b - a, s}, kAccent);
            }
            for (int y = r.y - phase * s; y < r.y + r.h; y += 6 * s) {
                const int a = std::max(y, r.y), b = std::min(y + 3 * s, r.y + r.h);
                if (b <= a) continue;
                cv.fill({r.x, a, s, b - a}, kAccent);
                cv.fill({r.x + r.w - s, a, s, b - a}, kAccent);
            }
        }
    }
    // The brush's ghost: what a click would make of the cell under the pointer.
    if (painting_ghost()) {
        const UiRect r = cell_rect(hover_.row, hover_.lane);
        cv.fill(r, with_alpha(kGridBg, 190));
        draw_cell(cv, r, hover_.row, hover_.lane, ghost_word(), 200);
    }
    // Hover and cursor.
    if (hover_valid_ && drag_ == Drag::None) cv.frame(cell_rect(hover_.row, hover_.lane), rgb(0xffffff, 120), 1);
    if (cursor_.row >= scroll_row_ && cursor_.row < scroll_row_ + vis) {
        const UiRect r = cell_rect(cursor_.row, cursor_.lane);
        const double pulse = 0.5 + 0.5 * std::sin(t * 5.0);
        cv.frame({r.x - s, r.y - s, r.w + 2 * s, r.h + 2 * s}, rgb(0xff4fd8, std::uint8_t(150 + 100 * pulse)), 2 * s);
    }
    // Lane labels under the grid, zoom buttons above it.
    for (std::size_t l = 0; l < kRoadLanes; ++l) {
        cv.text(grid_.x + int(l) * cell_w_ + (cell_w_ - 8 * s) / 2, grid_.y + grid_.h + 4 * s,
                std::to_string(l + 1), l == cursor_.lane ? kAccent2 : kFaint, s);
    }
    const int by = grid_area_.y + 4 * s;
    int range_x = gutter_.x;
    if (!touch_) {
        cv.text(gutter_.x, by + 2 * s, "ZOOM", kFaint, s);
        button(cv, {gutter_.x + 36 * s, by, 12 * s, 11 * s}, "-", false, Action::ZoomOut, 0, zoom_ > 0);
        button(cv, {gutter_.x + 50 * s, by, 12 * s, 11 * s}, "+", false, Action::ZoomIn, 0, zoom_ < kZoomCount - 1);
        range_x += 68 * s;
    }
    const std::string range = "Rows " + std::to_string(scroll_row_) + "-" +
                              std::to_string(std::min(doc_.rows(), scroll_row_ + vis)) + " of " +
                              std::to_string(doc_.rows());
    cv.text_clipped(range_x, by + 2 * s, range, kFaint, s, minimap_.x - range_x - 4 * s);
}

void EditorView::draw_minimap(UiCanvas& cv) {
    const int s = s_;
    const UiRect m = minimap_;
    cv.fill(m, kGridBg);
    cv.frame(m, kPanelEdge, 1);
    const std::size_t n = doc_.rows();
    if (n == 0 || m.h <= 2) return;
    const int lane_w = std::max(1, (m.w - 2 * s) / int(kRoadLanes));
    const int inner_h = m.h - 2;
    // At most 2*s pixels per row, so short roads are not stretched; long
    // roads are compressed to fit.
    const double ppr = std::min(double(inner_h) / double(n), double(2 * s));
    const int used_h = std::min(inner_h, int(std::ceil(ppr * double(n))));
    for (int py = 0; py < used_h; ++py) {
        const std::size_t row = std::size_t(double(py) / ppr);
        if (row >= n) break;
        const int y = m.y + m.h - 2 - py;
        for (std::size_t l = 0; l < kRoadLanes; ++l) {
            const std::uint16_t w = doc_.cell(row, l);
            if (w == 0) continue;
            const CellPaletteRoles roles = cell_palette_roles(w);
            const std::uint8_t idx = roles.top != kNoPaletteEntry ? roles.top : roles.deck;
            if (idx == kNoPaletteEntry) continue;
            cv.fill({m.x + s + int(l) * lane_w, y, lane_w, 1}, pal(idx));
        }
    }
    const std::size_t vis = visible_rows();
    const auto ypos = [&](std::size_t row) {
        return m.y + m.h - 1 - int(double(std::min(n, row)) * ppr);
    };
    const int y0 = ypos(scroll_row_ + vis), y1 = ypos(scroll_row_);
    cv.frame({m.x, y0, m.w, std::max(2, y1 - y0)}, kAccent, 1);
    cv.fill({m.x - 3 * s, ypos(cursor_.row), 3 * s, s}, kAccent2);
}

void EditorView::draw_right(UiCanvas& cv, double t) {
    const int s = s_;
    const UiRect p = right_;
    cv.fill(p, with_alpha(kPanel, 235));
    cv.fill({p.x, p.y, s, p.h}, kPanelEdge);
    const int x0 = p.x + 6 * s, w = p.w - 12 * s;
    int y = p.y + 4 * s;
    auto header = [&](const std::string& title) {
        cv.fill({x0 - 2 * s, y, w + 4 * s, 10 * s}, kHeader);
        cv.text_clipped(x0, y + s, title, kAccent, s, w);
        y += 12 * s;
    };

    // ---- the other view in a slot (2D: the shell paints the 3D view into
    // preview_rect()). A click on it, or F7, switches to that view.
    header(view3d_ ? "2D VIEW  F7" : "3D VIEW  F7");
    hit(preview_, Action::View3D, 0);
    if (view3d_) {
        // Editing in 3D: the slot shows the road top-down, the rows the 3D
        // view shows (from a little behind the camera to its horizon).
        cv.fill(preview_, kGridBg);
        constexpr int kRowsShown = 12;
        const int ch = std::max(2, preview_.h / kRowsShown);
        const int cw = std::max(2, preview_.w / int(kRoadLanes));
        const int gx = preview_.x + (preview_.w - cw * int(kRoadLanes)) / 2;
        const long first = long(std::floor(camera_row_ - 2.5));
        const auto cell_at = [&](long row, std::size_t lane) {
            const long k = row - first;
            return UiRect{gx + int(lane) * cw, preview_.y + preview_.h - int(k + 1) * ch, cw, ch};
        };
        for (long k = 0; k < kRowsShown; ++k) {
            const long row = first + k;
            if (row < 0 || row >= long(doc_.rows())) continue;
            for (std::size_t lane = 0; lane < kRoadLanes; ++lane) {
                draw_cell(cv, cell_at(row, lane), std::size_t(row), lane, doc_.cell(std::size_t(row), lane));
            }
        }
        const CellPos start = start_cell();
        if (long(start.row) >= first && long(start.row) < first + kRowsShown) {
            const UiRect r = cell_at(long(start.row), start.lane);
            chevron(cv, float(r.x) + float(r.w) * 0.5f, float(r.y) + float(r.h) * 0.5f,
                    float(std::max(4, std::min(r.h * 9 / 10, r.w * 3 / 5))), rgb(0x6fff9a));
        }
        if (long(cursor_.row) >= first && long(cursor_.row) < first + kRowsShown) {
            const double pulse = 0.5 + 0.5 * std::sin(t * 5.0);
            cv.frame(cell_at(long(cursor_.row), cursor_.lane), rgb(0x3fd0ff, std::uint8_t(170 + 85 * pulse)),
                     std::max(1, s));
        }
        if (hover_valid_ && long(hover_.row) >= first && long(hover_.row) < first + kRowsShown) {
            cv.frame(cell_at(long(hover_.row), hover_.lane), rgb(0xf2f2ff, 160), 1);
        }
    } else if (!preview_active_) {
        cv.vertical_gradient(preview_, rgb(0x0a0c2a), rgb(0x1a0b2e));
        const int hy = preview_.y + preview_.h * 2 / 5;
        const int cx = preview_.x + preview_.w / 2;
        for (int k = 0; k < 10; ++k) {
            const double z = std::fmod(k + t * 1.5, 10.0) / 10.0;
            const int yy = hy + int(z * z * (preview_.h - (hy - preview_.y)));
            cv.fill({preview_.x + 4 * s, yy, preview_.w - 8 * s, 1}, rgb(0x3fd0ff, 30));
        }
        for (int i = -3; i <= 4; ++i) {
            for (int yy = hy; yy < preview_.y + preview_.h; yy += 2) {
                const double k = double(yy - hy) / double(preview_.y + preview_.h - hy);
                const int x = cx + int((double(i) - 0.5) * (8.0 + k * double(preview_.w) / 7.0));
                cv.fill({x, yy, 1, 1}, rgb(0xff4fd8, 60));
            }
        }
        // Turned off with F6: the same key turns it on again.
        const std::string off = "F6 shows the road";
        cv.text(preview_.x + (preview_.w - UiCanvas::text_width(off, s)) / 2, preview_.y + 10 * s, off, kDim, s);
    }
    cv.frame({preview_.x - s, preview_.y - s, preview_.w + 2 * s, preview_.h + 2 * s},
             preview_active_ ? kAccent : kPanelEdge, 1);
    y = preview_.y + preview_.h + 4 * s;

    // ---- cell inspector: one line of swatches and the semantic description.
    const CellPos at = hover_valid_ && drag_ == Drag::None ? hover_ : cursor_;
    const std::uint16_t word = doc_.cell(at.row, at.lane);
    const CellPos start = start_cell();
    header("ROW " + std::to_string(at.row) + "  LANE " + std::to_string(at.lane + 1) +
           (at.row == start.row && at.lane == start.lane ? "  START" : ""));
    {
        const CellPaletteRoles roles = cell_palette_roles(word);
        int vx = x0;
        for (const std::uint8_t idx : {roles.deck, roles.top}) {
            if (idx == kNoPaletteEntry) continue;
            cv.fill({vx, y, 8 * s, 8 * s}, pal(idx));
            cv.frame({vx, y, 8 * s, 8 * s}, rgb(0x000000, 140), 1);
            vx += 10 * s;
        }
        cv.text_clipped(vx, y, sentence(describe_cell(word)), word ? kText : kFaint, s, x0 + w - vx);
        y += 12 * s;
    }

    // ---- the map's settings (its name is in the top bar)
    header("MAP");
    {
        const LevelConfig& c = doc_.road().config;
        // The three settings, then the map's length in rows.
        const long values[4] = {c.gravity, c.fuel_distance, c.oxygen_time, long(doc_.rows())};
        const Field fields[4] = {Field::Gravity, Field::Fuel, Field::Oxygen, Field::Rows};
        const long lo[4] = {kEditorGravityMin, kEditorFuelMin, kEditorOxygenMin, 1};
        const long hi[4] = {kEditorGravityMax, kEditorFuelMax, kEditorOxygenMax, long(kOriginalMaxRoadRows)};
        for (int i = 0; i < 4; ++i) {
            cv.text(x0, y + 2 * s, i < 3 ? kConfigNames[i] : "Rows", kDim, s);
            const UiRect minus{x0 + w - 62 * s, y, 11 * s, 11 * s};
            const UiRect val{minus.x + 13 * s, y, 34 * s, 11 * s};
            const UiRect plus{val.x + val.w + 2 * s, y, 11 * s, 11 * s};
            button(cv, minus, "-", false, Action::ConfigMinus, fields[i]);
            button(cv, plus, "+", false, Action::ConfigPlus, fields[i]);
            const bool editing = field_ == fields[i];
            if (editing) field_rect_ = val;
            cv.fill(val, editing ? rgb(0x000000) : rgb(0x0a0c26));
            cv.frame(val, editing ? kAccent : kPanelEdge, 1);
            const std::string text =
                editing ? field_text_ + ((int(t * 2) % 2) ? "_" : "") : std::to_string(values[i]);
            const bool out_of_range = values[i] < lo[i] || values[i] > hi[i];
            cv.text(val.x + val.w - UiCanvas::text_width(text, s) - 3 * s, y + 2 * s, text,
                    out_of_range && !editing ? kWarn : kText, s);
            hit(val, Action::ConfigEdit, fields[i]);
            y += 13 * s;
        }
        if (!background_label_.empty()) {
            // The background is its own button: a click chooses another.
            const int lw = UiCanvas::text_width("Background", s) + s;
            cv.text(x0, y + 2 * s, "Background", kDim, s);
            button(cv, {x0 + lw, y, w - lw, 11 * s},
                   UiCanvas::clipped(sentence(background_label_), s, w - lw - 2 * s), false, Action::Command,
                   EditorCommand::Kind::Background);
            y += 13 * s;
        }
    }

    // ---- colours: Basic (one colour per group) or Advanced (every entry)
    {
        const int tab_w = (w + 4 * s - 2 * s) / 2;
        button(cv, {x0 - 2 * s, y, tab_w, 10 * s}, "BASIC", !palette_advanced_, Action::PaletteTab, 0);
        button(cv, {x0 - 2 * s + tab_w + 2 * s, y, tab_w, 10 * s}, "ADVANCED", palette_advanced_,
               Action::PaletteTab, 1);
        y += 12 * s;
    }
    if (palette_advanced_) {
        const int cols = 12;
        const int sw = w / cols, sh = 9 * s;
        for (int i = 0; i < int(kRoadsPaletteColorCount); ++i) {
            const UiRect r{x0 + (i % cols) * sw, y + (i / cols) * (sh + s), sw - s, sh};
            cv.fill(r, pal(std::uint8_t(i)));
            if (is_base_palette_entry(std::uint8_t(i))) {
                cv.fill({r.x, r.y, std::max(1, 2 * s), std::max(1, s)}, rgb(0xffffff, 170));
            }
            if (i == palette_index_) cv.frame({r.x - s, r.y - s, r.w + 2 * s, r.h + 2 * s}, kText, s);
            hit(r, Action::PaletteEntry, i);
        }
        y += 6 * (sh + s) + 3 * s;
    } else {
        // A group's entry: its base colour (the one Basic edits).
        palette_index_ = palette_group(palette_index_);
        // A swatch of a group: its colour over a strip of its shades.
        const auto group = [&](UiRect r, std::uint8_t base, std::initializer_list<std::uint8_t> shades,
                               bool selectable, const char* label) {
            cv.fill(r, pal(base));
            const int strip = std::max(2, r.h / 4);
            const int n = int(shades.size());
            int k = 0;
            for (const std::uint8_t e : shades) {
                const int a = r.x + r.w * k / n, b = r.x + r.w * (k + 1) / n;
                cv.fill({a, r.y + r.h - strip, b - a, strip}, pal(e));
                ++k;
            }
            const Rgba ink = luminance(pal(base)) > 120 ? rgb(0x000000) : rgb(0xffffff);
            if (label) cv.text(r.x + 2 * s, r.y + (r.h - strip - 8 * s) / 2, label, ink, s);
            if (is_special_colour(base) && base < 16) {
                const std::string g(1, effect_glyph(surface_effect(base)));
                cv.text(r.x + (r.w - 8 * s) / 2, r.y + (r.h - strip - 8 * s) / 2, g, ink, s);
            }
            if (base == palette_index_) cv.frame({r.x - s, r.y - s, r.w + 2 * s, r.h + 2 * s}, kText, s);
            if (selectable) hit(r, Action::PaletteEntry, base);
        };
        cv.text(x0, y, "Deck", kDim, s);
        y += 9 * s;
        const int sw = w / 10, sh = 12 * s;
        int k = 0;
        for (std::uint8_t c = 1; c < 16; ++c) {
            if (is_special_colour(c)) continue;
            const UiRect r{x0 + k * sw, y, sw - s, sh};
            group(r, c, {std::uint8_t(c + kSlabFrontBase), std::uint8_t(c + kSlabRightBase),
                         std::uint8_t(c + kSlabLeftBase)},
                  true, nullptr);
            ++k;
        }
        // (The surface effects keep their colours, the same in every original
        // road so players know them: only Advanced changes them.)
        y += sh + 3 * s;
        const int half = (w - 2 * s) / 2;
        group({x0, y, half, sh}, kWallColour, {kWallFront, kWallRight, kWallLeft, kWallInside}, true, "BLOCKS");
        group({x0 + half + 2 * s, y, half, sh}, kTunnelColour,
              {kTunnelFront, kTunnelInside, kTunnelSide2, kTunnelSide3, kTunnelSide4}, true, "TUNNEL");
        y += sh + 4 * s;
    }
    {
        const std::uint8_t e = palette_index_;
        const VgaColor c = doc_.road().palette[e];
        std::string role;
        if (palette_advanced_) {
            role = palette_entry_role(e);
        } else {
            role = e == kWallColour     ? "Block tops and sides"
                   : e == kTunnelColour ? "Tunnel"
                                        : "Deck colour " + std::to_string(e);
        }
        cv.text_clipped(x0, y, role, kDim, s, w);
        y += 10 * s;
        const char* names[3] = {"R", "G", "B"};
        const std::uint8_t vals[3] = {c.red, c.green, c.blue};
        const Rgba tints[3] = {rgb(0xff5f5f), rgb(0x6fff9a), rgb(0x5fa8ff)};
        for (int ch = 0; ch < 3; ++ch) {
            cv.text(x0, y + s, names[ch], tints[ch], s);
            const UiRect minus{x0 + 10 * s, y, 10 * s, 10 * s};
            const UiRect bar{minus.x + 12 * s, y + s, w - 10 * s - 12 * s - 12 * s - 20 * s, 8 * s};
            const UiRect plus{bar.x + bar.w + 2 * s, y, 10 * s, 10 * s};
            button(cv, minus, "-", false, Action::ChannelMinus, ch);
            button(cv, plus, "+", false, Action::ChannelPlus, ch);
            cv.fill(bar, rgb(0x05061a));
            cv.fill({bar.x, bar.y, bar.w * vals[ch] / 63, bar.h}, with_alpha(tints[ch], 200));
            cv.frame(bar, kPanelEdge, 1);
            hit(bar, Action::ChannelBar, ch);
            cv.text(plus.x + plus.w + 3 * s, y + s, std::to_string(vals[ch]), kText, s);
            y += 11 * s;
        }
        if (palette_advanced_) {
            const int bw = (w - 4 * s) / 3;
            // Six letters a button: whether a colour's shades follow it
            // (the status line says which), all shades worked out again,
            // and back to the colours the map was opened with.
            button(cv, {x0, y, bw, 11 * s}, derive_shades ? "AUTO" : "MANUAL", derive_shades, Action::DeriveToggle);
            button(cv, {x0 + bw + 2 * s, y, bw, 11 * s}, "SHADE", false, Action::DeriveAll);
            button(cv, {x0 + 2 * (bw + 2 * s), y, bw, 11 * s}, "REVERT", false, Action::PaletteRestore);
        } else {
            // Back to the colours the map was opened with, or the editor's defaults.
            const int bw = (w - 2 * s) / 2;
            button(cv, {x0, y, bw, 11 * s}, "REVERT", false, Action::PaletteRestore);
            button(cv, {x0 + bw + 2 * s, y, w - bw - 2 * s, 11 * s}, "DEFAULTS", false, Action::PaletteDefault);
        }
    }
}

void EditorView::draw_status(UiCanvas& cv, double t) {
    const int s = s_;
    const UiRect r = status_bar_;
    cv.fill(r, rgb(0x000000, 170));
    cv.fill({r.x, r.y, r.w, s}, with_alpha(kAccent, 70));
    const int x = 8 * s;
    const int y1 = r.y + 4 * s, y2 = r.y + 15 * s;
    draw_status_line(cv, r, y1, {x, y1 - s, 0, 10 * s}, t);

    // Line 2: key hints, the longest variant that fits.
    static const char* const variants[] = {
        "Click Paint  Right-click Pick  Enter Play  F7 2D/3D  Ctrl+S Save  Esc Back",
        "Enter Play  F7 2D/3D  Ctrl+S Save  Esc Back",
        "Enter Play  Ctrl+S Save  Esc Back",
    };
    for (const char* v : variants) {
        const std::string h = v;
        if (UiCanvas::text_width(h, s) <= r.w - 16 * s || v == variants[2]) {
            cv.text_clipped(x, y2, h, kAccent, s, r.w - 16 * s);
            break;
        }
    }
}

// `issue_hit` is where a click steps to the next problem: its x, y and
// height (its width reaches to the right part; 0 = as far as the text).
void EditorView::draw_status_line(UiCanvas& cv, UiRect r, int y1, UiRect issue_hit, double t) {
    const int s = s_;
    const int x = r.x + 8 * s;

    // Line 1, right: transient status message, else the cursor position.
    std::string right;
    Rgba right_colour = kDim;
    if (!status_.empty() && t >= status_time_ && t - status_time_ < 4.0) {
        right = status_;
        right_colour = status_error_ ? kBad : kGood;
    } else {
        right = "Row " + std::to_string(cursor_.row) + " of " + std::to_string(doc_.rows()) + ", lane " +
                std::to_string(cursor_.lane + 1);
    }
    const int rw = std::min(UiCanvas::text_width(right, s), r.w / 2 - 8 * s);
    cv.text_clipped(r.x + r.w - rw - 8 * s, y1, right, right_colour, s, rw);

    // Line 1, left: validation summary and the current issue.
    std::size_t errors = 0, warnings = 0;
    for (const auto& i : issues_) (i.severity == RoadIssue::Severity::Error ? errors : warnings)++;
    const int room = r.w - rw - 24 * s;
    if (issues_.empty()) {
        cv.text(x, y1, std::string(1, kGlyphOk) + " Map OK", kGood, s);
    } else {
        const std::string summary = errors ? std::to_string(errors) + (errors == 1 ? " problem" : " problems")
                                           : std::to_string(warnings) + (warnings == 1 ? " note" : " notes");
        const Rgba col = errors ? kBad : kWarn;
        const int w = cv.text(x, y1, summary, col, s);
        const RoadIssue& is = issues_[std::min(issue_cursor_, issues_.size() - 1)];
        std::string msg = " " + is.message;
        if (is.row || is.lane) msg += " (row " + std::to_string(is.row) + ")";
        // How to reach the next one, where there is room to say it.
        const std::string next = touch_ ? "  (tap for the next)" : "  (F8 for the next)";
        if (issues_.size() > 1 && UiCanvas::text_width(msg + next, s) <= room - w) msg += next;
        cv.text_clipped(x + w, y1, msg, col, s, std::max(0, room - w));
        hit({issue_hit.x, issue_hit.y, std::max(w, room), issue_hit.h}, Action::Issue, int(issue_cursor_ + 1));
    }
}


// ------------------------------------------------------------- 3D editing

void EditorView::set_view3d(bool on) {
    if (on == view3d_) return;
    view3d_ = on;
    if (on) {
        // The game's lens shows the camera row in the upper half and the rows
        // just behind it (where the ship sits) large in the lower half: put
        // the cursor there.
        camera_row_ = std::max(0.0, double(cursor_.row) + 0.8);
        set_status("3D view");
    } else {
        scroll_to_row(cursor_.row > std::size_t(visible_rows() / 2) ? cursor_.row - std::size_t(visible_rows() / 2) : 0);
        set_status("2D view");
    }
}

void EditorView::follow_cursor3d() {
    // Keep the cursor in the near part of the lens (from a little under two
    // rows behind the camera to two and a half ahead), where cells are
    // large enough to work on.
    const double row = double(cursor_.row);
    if (row < camera_row_ - 1.8) camera_row_ = row + 1.8;
    if (row > camera_row_ + 2.5) camera_row_ = row - 2.5;
    // The road view starts at row 0 (the ship's position is unsigned), so
    // the camera stops there as well.
    camera_row_ = std::max(0.0, camera_row_);
    scroll_row_ = std::size_t(camera_row_);
}

bool EditorView::to_screen3d(float x, float y, float z, float& sx, float& sy) const {
    const UiRect& r = view3d_rect_;
    if (r.w <= 0 || r.h <= 0) return false;
    ProductViewportRequest request;
    request.drawable_width = r.w;
    request.drawable_height = r.h;
    request.mode = ProductPresentationMode::EnhancedGeometry;
    request.pixel_aspect = vga_aspect_ ? ProductPixelAspect::VgaCorrected4x3 : ProductPixelAspect::Square;
    request.widescreen = true;
    const ProductViewportLayout layout = make_product_viewport_layout(request);
    ProductRecoveredProjection projection;
    // As make_product_presentation_packet places it: the camera row, the
    // cells' depth offset, less the original's average phase lag.
    projection.camera_track = float(camera_row_) + kProductRoadCellDepthOffset - kProductOriginalPhaseLag;
    projection.central_x_scale = float(layout.central_logical.width) / float(std::max(1, layout.content.width));
    const float depth = z - projection.camera_track;
    if (depth <= projection.near_clip || depth >= projection.vanishing_depth) return false;
    const ProductProjectedPoint p = project_product_point(projection, x, y, z);
    // Clip space to canvas pixels (GL y runs up; the layout is centred).
    sx = float(r.x + layout.content.x) + (p.clip_x + 1.0f) * 0.5f * float(layout.content.width);
    sy = float(r.y + r.h) - (float(layout.content.y) + (p.clip_y + 1.0f) * 0.5f * float(layout.content.height));
    return true;
}

// The height of a cell's top surface in lane units (as the scene mesh
// builds it): the deck for decks and tubes, a half or full block otherwise.
float EditorView::cell_top3d(std::size_t row, std::size_t lane) const {
    if (row >= doc_.rows()) return 0.0f;
    const std::uint16_t word = doc_.cell(row, lane);
    switch ((word >> 8) & 0x0F) {
    case 2:
    case 3: return kProductHalfStructureHeight;
    case 4:
    case 5: return kProductFullStructureHeight;
    default: return 0.0f;
    }
}

namespace {
// Whether (px, py) is inside the convex quad a-b-c-d (either winding).
bool inside_quad(const float (&qx)[4], const float (&qy)[4], float px, float py) {
    int sign = 0;
    for (int i = 0; i < 4; ++i) {
        const int j = (i + 1) % 4;
        const float cross = (qx[j] - qx[i]) * (py - qy[i]) - (qy[j] - qy[i]) * (px - qx[i]);
        const int s = cross > 0 ? 1 : cross < 0 ? -1 : 0;
        if (s == 0) continue;
        if (sign == 0) sign = s;
        else if (s != sign) return false;
    }
    return true;
}
} // namespace

bool EditorView::cell_center3d(std::size_t row, std::size_t lane, float& x, float& y) const {
    const float cx = float(lane) - float(kRoadLanes) * 0.5f + 0.5f;
    const float cz = float(row) + kProductRoadCellDepthOffset + 0.5f;
    return to_screen3d(cx, cell_top3d(row, lane), cz, x, y) && view3d_rect_.contains(int(x), int(y));
}

bool EditorView::cell_at3d(float x, float y, CellPos& out) const {
    if (!view3d_rect_.contains(int(x), int(y))) return false;
    // Nearest rows first: they are drawn in front of the ones behind.
    const long first = long(std::floor(camera_row_ - 2.5));
    const long last = long(std::ceil(camera_row_ + 8.0));
    // Past the road's end too (empty, at the road's level): painting there
    // grows the road, as in 2D.
    for (long row = std::max(0L, first); row <= last && row < long(kMaxEditorRows); ++row) {
        for (std::size_t lane = 0; lane < kRoadLanes; ++lane) {
            const float x0 = float(lane) - float(kRoadLanes) * 0.5f, x1 = x0 + 1.0f;
            const float z0 = float(row) + kProductRoadCellDepthOffset, z1 = z0 + 1.0f;
            const float top = cell_top3d(std::size_t(row), lane);
            float qx[4], qy[4];
            // The top face...
            if (to_screen3d(x0, top, z0, qx[0], qy[0]) && to_screen3d(x1, top, z0, qx[1], qy[1]) &&
                to_screen3d(x1, top, z1, qx[2], qy[2]) && to_screen3d(x0, top, z1, qx[3], qy[3]) &&
                inside_quad(qx, qy, x, y)) {
                out = {std::size_t(row), lane};
                return true;
            }
            // ...and the front of a raised block.
            if (top > 0.0f && to_screen3d(x0, 0.0f, z0, qx[0], qy[0]) && to_screen3d(x1, 0.0f, z0, qx[1], qy[1]) &&
                to_screen3d(x1, top, z0, qx[2], qy[2]) && to_screen3d(x0, top, z0, qx[3], qy[3]) &&
                inside_quad(qx, qy, x, y)) {
                out = {std::size_t(row), lane};
                return true;
            }
        }
    }
    return false;
}

bool EditorView::painting_ghost() const {
    return tool_ == Tool::Paint && hover_valid_ && drag_ == Drag::None && field_ == Field::None &&
           hover_.row <= doc_.rows();
}

std::uint16_t EditorView::ghost_word() const {
    const std::uint16_t now = hover_.row < doc_.rows() ? doc_.cell(hover_.row, hover_.lane) : 0;
    return brush_.apply(now);
}

// The brush's ghost in the 3D view: the cell a click would make, as a
// see-through solid in the game's shapes (scene mesh proportions), only the
// faces turned to the camera.
void EditorView::draw_ghost3d(UiCanvas& cv) const {
    const std::uint16_t w = ghost_word();
    const RoadCellFields f = decode_cell(w);
    if (w == 0 || !f.structure_valid()) return;
    constexpr std::uint8_t kGhost = 150;
    const int ox = view3d_rect_.x, oy = view3d_rect_.y;
    const float x0 = float(hover_.lane) - float(kRoadLanes) * 0.5f, x1 = x0 + 1.0f, xc = x0 + 0.5f;
    const float z0 = float(hover_.row) + kProductRoadCellDepthOffset, z1 = z0 + 1.0f;
    // The eye of the game's lens (ProductRecoveredProjection): over the road's
    // middle, near_bias behind the camera row.
    const ProductRecoveredProjection lens;
    const float eye_y = lens.camera_height;
    const float eye_z = float(camera_row_) + kProductRoadCellDepthOffset - kProductOriginalPhaseLag - lens.near_bias;
    struct P3 {
        float x, y, z;
    };
    // One face: drawn when its outward normal (nx, ny, nz) faces the eye.
    const auto face = [&](std::initializer_list<P3> corners, float nx, float ny, float nz, std::uint8_t colour) {
        float cx = 0, cy = 0, cz = 0;
        for (const P3& p : corners) {
            cx += p.x;
            cy += p.y;
            cz += p.z;
        }
        const float n = float(corners.size());
        if (nx * (0.0f - cx / n) + ny * (eye_y - cy / n) + nz * (eye_z - cz / n) <= 0.0f) return;
        float xs[8], ys[8];
        int k = 0;
        for (const P3& p : corners) {
            float sx = 0, sy = 0;
            if (!to_screen3d(p.x, p.y, p.z, sx, sy)) return;
            xs[k] = sx - float(ox);
            ys[k] = sy - float(oy);
            ++k;
        }
        cv.fill_convex(xs, ys, k, with_alpha(pal(colour), kGhost));
    };
    // A box from y0 to y1 over the cell: top, front and the side the eye sees.
    const auto box = [&](float y0, float y1, std::uint8_t top, std::uint8_t front, std::uint8_t right,
                         std::uint8_t left, bool front_face) {
        face({{x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}}, 0, 1, 0, top);
        if (front_face) face({{x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0}}, 0, 0, -1, front);
        face({{x1, y0, z0}, {x1, y0, z1}, {x1, y1, z1}, {x1, y1, z0}}, 1, 0, 0, right);
        face({{x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}}, -1, 0, 0, left);
    };
    constexpr int kArc = 12;
    const auto arc = [](float a, float b, int k) {  // a half-ellipse, left foot to right foot
        const float angle = 3.14159265f * (1.0f - float(k) / float(kArc));
        return std::pair<float, float>{a * std::cos(angle), b * std::sin(angle)};
    };
    if (f.slab) {
        box(-kProductDeckThickness, 0.0f, f.slab, std::uint8_t(f.slab + kSlabFrontBase),
            std::uint8_t(f.slab + kSlabRightBase), std::uint8_t(f.slab + kSlabLeftBase), true);
    }
    if (f.structure == 0) return;
    const CellStructure st = f.structure_type();
    if (st == CellStructure::Tunnel) {
        // The tube: its front ring and its outer skin.
        const float ao = 0.5f, bo = kProductTubeOuterHeight;
        const float ai = kProductTubeInnerHalfWidth, bi = kProductTubeInnerHeight;
        for (int k = 0; k < kArc; ++k) {
            const auto [oa, oya] = arc(ao, bo, k);
            const auto [ob, oyb] = arc(ao, bo, k + 1);
            const auto [ia, iya] = arc(ai, bi, k);
            const auto [ib, iyb] = arc(ai, bi, k + 1);
            face({{xc + oa, oya, z0}, {xc + ob, oyb, z0}, {xc + ib, iyb, z0}, {xc + ia, iya, z0}}, 0, 0, -1,
                 kTunnelFront);
            const float mx = (oa + ob) * 0.5f / ao, my = (oya + oyb) * 0.5f / bo;  // the skin's normal
            face({{xc + oa, oya, z0}, {xc + ob, oyb, z0}, {xc + ob, oyb, z1}, {xc + oa, oya, z1}}, mx, my, 0,
                 kTunnelColour);
        }
        return;
    }
    const CellPaletteRoles roles = cell_palette_roles(w);
    const float h = structure_height(st) == 2 ? kProductFullStructureHeight : kProductHalfStructureHeight;
    box(0.0f, h, roles.top, kWallFront, kWallRight, kWallLeft, !structure_is_open(st));
    if (structure_is_open(st)) {
        // The front around the arch's opening: the two piers, then strips
        // from the arch up to the block's top.
        const float a = kProductTunnelOpeningHalfWidth, b = kProductTunnelOpeningHeight;
        face({{x0, 0, z0}, {xc - a, 0, z0}, {xc - a, h, z0}, {x0, h, z0}}, 0, 0, -1, kWallFront);
        face({{xc + a, 0, z0}, {x1, 0, z0}, {x1, h, z0}, {xc + a, h, z0}}, 0, 0, -1, kWallFront);
        for (int k = 0; k < kArc; ++k) {
            const auto [pa, ya] = arc(a, b, k);
            const auto [pb, yb] = arc(a, b, k + 1);
            face({{xc + pa, ya, z0}, {xc + pb, yb, z0}, {xc + pb, h, z0}, {xc + pa, h, z0}}, 0, 0, -1, kWallFront);
        }
    }
}

namespace {
// The 3D grid's lines before they go onto the overlay: a strength per pixel.
// A line drawn twice (an edge two cells share) stays as light as once, and a
// block or a tube erases what it hides of the lines drawn before it.
class GridMask {
public:
    GridMask(int w, int h) : w_(std::max(0, w)), h_(std::max(0, h)), a_(std::size_t(w_) * std::size_t(h_), 0) {}

    void line(float ax, float ay, float bx, float by, std::uint8_t v) {
        int x0 = int(std::floor(ax)), y0 = int(std::floor(ay));
        const int x1 = int(std::floor(bx)), y1 = int(std::floor(by));
        const int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0);
        const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        for (int guard = 0; guard < 100000; ++guard) {
            put(x0, y0, v);
            if (x0 == x1 && y0 == y1) break;
            const int e2 = 2 * err;
            if (e2 >= dy) {
                err += dy;
                x0 += sx;
            }
            if (e2 <= dx) {
                err += dx;
                y0 += sy;
            }
        }
    }

    // Clears the pixels whose centres are inside a convex polygon.
    void erase(const float* xs, const float* ys, int n) {
        if (n < 3) return;
        float top = ys[0], bottom = ys[0];
        for (int i = 1; i < n; ++i) {
            top = std::min(top, ys[i]);
            bottom = std::max(bottom, ys[i]);
        }
        const int y0 = std::max(0, int(std::ceil(top - 0.5f)));
        const int y1 = std::min(h_ - 1, int(std::floor(bottom - 0.5f)));
        for (int y = y0; y <= y1; ++y) {
            const float yc = float(y) + 0.5f;
            float left = 1e30f, right = -1e30f;
            for (int i = 0; i < n; ++i) {
                const int j = (i + 1) % n;
                const float ya = ys[i], yb = ys[j];
                if (yc < std::min(ya, yb) || yc > std::max(ya, yb) || ya == yb) continue;
                const float x = xs[i] + (xs[j] - xs[i]) * (yc - ya) / (yb - ya);
                left = std::min(left, x);
                right = std::max(right, x);
            }
            if (left > right) continue;
            const int xa = std::max(0, int(std::ceil(left - 0.5f)));
            const int xb = std::min(w_ - 1, int(std::floor(right - 0.5f)));
            for (int x = xa; x <= xb; ++x) a_[std::size_t(y) * std::size_t(w_) + std::size_t(x)] = 0;
        }
    }

    template <typename F>
    void each(F f) const {
        for (int y = 0; y < h_; ++y) {
            for (int x = 0; x < w_; ++x) {
                const std::uint8_t v = a_[std::size_t(y) * std::size_t(w_) + std::size_t(x)];
                if (v) f(x, y, v);
            }
        }
    }

private:
    void put(int x, int y, std::uint8_t v) {
        if (x < 0 || y < 0 || x >= w_ || y >= h_) return;
        std::uint8_t& p = a_[std::size_t(y) * std::size_t(w_) + std::size_t(x)];
        p = std::max(p, v);
    }

    int w_, h_;
    std::vector<std::uint8_t> a_;
};
} // namespace

// The grid on the cells' tops as the scene mesh builds them: decks at the
// road, walls and arches on their tops, tubes along their feet with the
// tube's arc across each row. Painted far rows first and, in a row, the outer
// lanes first (the lens looks from over the road's middle); a block or a tube
// first erases the lines it hides, then draws its own. Rows 0, 10, 20...
// stronger; cells with nothing in them faint, at the road's level.
void EditorView::draw_grid3d(UiCanvas& cv) const {
    if (doc_.rows() == 0) return;
    const float ox = float(view3d_rect_.x), oy = float(view3d_rect_.y);
    GridMask mask(cv.width(), cv.height());
    struct P3 {
        float x, y, z;
    };
    const auto project = [&](const P3& p, float& sx, float& sy) {
        if (!to_screen3d(p.x, p.y, p.z, sx, sy)) return false;
        sx -= ox;
        sy -= oy;
        return true;
    };
    const auto edge = [&](P3 a, P3 b, std::uint8_t v) {
        float ax, ay, bx, by;
        if (project(a, ax, ay) && project(b, bx, by)) mask.line(ax, ay, bx, by, v);
    };
    constexpr int kArc = 12;
    const auto hide = [&](std::initializer_list<P3> corners) {
        float xs[kArc + 2], ys[kArc + 2];
        int k = 0;
        for (const P3& p : corners) {
            if (k == kArc + 2 || !project(p, xs[k], ys[k])) return;
            ++k;
        }
        mask.erase(xs, ys, k);
    };
    // The tube's outer arc, left foot to right foot.
    const auto arc = [](float xc, float z, int k) {
        const float angle = 3.14159265f * (1.0f - float(k) / float(kArc));
        return P3{xc + 0.5f * std::cos(angle), kProductTubeOuterHeight * std::sin(angle), z};
    };
    constexpr std::uint8_t kStrong = 255, kNormal = 150, kFaint = 60;
    // Outer lanes first.
    std::array<std::size_t, kRoadLanes> lanes{};
    for (std::size_t i = 0; i < kRoadLanes; ++i) lanes[i] = i;
    std::stable_sort(lanes.begin(), lanes.end(), [](std::size_t a, std::size_t b) {
        return std::abs(float(a) + 0.5f - float(kRoadLanes) * 0.5f) > std::abs(float(b) + 0.5f - float(kRoadLanes) * 0.5f);
    });
    const long first = std::max(0L, long(std::floor(camera_row_ - 2.5)));
    // Past the end too: faint, the cells a brush can still reach.
    const long last = std::min(long(kMaxEditorRows) - 1, long(std::ceil(camera_row_ + 8.0)));
    for (long row = last; row >= first; --row) {
        const float z0 = float(row) + kProductRoadCellDepthOffset, z1 = z0 + 1.0f;
        const std::uint8_t front_v = row % 10 == 0 ? kStrong : kNormal;
        const std::uint8_t back_v = (row + 1) % 10 == 0 ? kStrong : kNormal;
        for (const std::size_t lane : lanes) {
            const float x0 = float(lane) - float(kRoadLanes) * 0.5f, x1 = x0 + 1.0f, xc = x0 + 0.5f;
            const RoadCellFields f = decode_cell(doc_.cell(std::size_t(row), lane));
            const auto outline = [&](float y, std::uint8_t front, std::uint8_t back, std::uint8_t side) {
                edge({x0, y, z0}, {x1, y, z0}, front);
                edge({x0, y, z1}, {x1, y, z1}, back);
                edge({x0, y, z0}, {x0, y, z1}, side);
                edge({x1, y, z0}, {x1, y, z1}, side);
            };
            if (f.slab == 0 && f.structure == 0) {
                outline(0.0f, kFaint, kFaint, kFaint);
                continue;
            }
            if (f.structure_valid() && f.structure != 0 && f.structure_type() == CellStructure::Tunnel) {
                // The tube as a solid: its front and its skin.
                hide({arc(xc, z0, 0), arc(xc, z0, 1), arc(xc, z0, 2), arc(xc, z0, 3), arc(xc, z0, 4),
                      arc(xc, z0, 5), arc(xc, z0, 6), arc(xc, z0, 7), arc(xc, z0, 8), arc(xc, z0, 9),
                      arc(xc, z0, 10), arc(xc, z0, 11), arc(xc, z0, 12)});
                for (int k = 0; k < kArc; ++k) {
                    const P3 a = arc(xc, z0, k), b = arc(xc, z0, k + 1);
                    hide({a, b, {b.x, b.y, z1}, {a.x, a.y, z1}});
                }
                edge({x0, 0.0f, z0}, {x0, 0.0f, z1}, kNormal);
                edge({x1, 0.0f, z0}, {x1, 0.0f, z1}, kNormal);
                for (int k = 0; k < kArc; ++k) {
                    edge(arc(xc, z0, k), arc(xc, z0, k + 1), front_v);
                    edge(arc(xc, z1, k), arc(xc, z1, k + 1), back_v);
                }
                continue;
            }
            const float h = cell_top3d(std::size_t(row), lane);
            if (h > 0.0f) {
                // What the block hides: its top, its front (round an arch's
                // opening, through which the road beyond shows) and the side
                // turned to the lens.
                hide({{x0, h, z0}, {x1, h, z0}, {x1, h, z1}, {x0, h, z1}});
                if (structure_is_open(f.structure_type())) {
                    const float a = kProductTunnelOpeningHalfWidth, b = kProductTunnelOpeningHeight;
                    hide({{x0, 0, z0}, {xc - a, 0, z0}, {xc - a, h, z0}, {x0, h, z0}});
                    hide({{xc + a, 0, z0}, {x1, 0, z0}, {x1, h, z0}, {xc + a, h, z0}});
                    for (int k = 0; k < kArc; ++k) {
                        const float pa = 3.14159265f * (1.0f - float(k) / float(kArc));
                        const float pb = 3.14159265f * (1.0f - float(k + 1) / float(kArc));
                        const float xa = xc + a * std::cos(pa), ya = b * std::sin(pa);
                        const float xb = xc + a * std::cos(pb), yb = b * std::sin(pb);
                        hide({{xa, ya, z0}, {xb, yb, z0}, {xb, h, z0}, {xa, h, z0}});
                    }
                } else {
                    hide({{x0, 0, z0}, {x1, 0, z0}, {x1, h, z0}, {x0, h, z0}});
                }
                if (x0 > 0.0f) hide({{x0, 0, z0}, {x0, 0, z1}, {x0, h, z1}, {x0, h, z0}});
                if (x1 < 0.0f) hide({{x1, 0, z0}, {x1, 0, z1}, {x1, h, z1}, {x1, h, z0}});
            }
            outline(h, front_v, back_v, kNormal);
        }
    }
    mask.each([&](int x, int y, std::uint8_t v) { cv.fill({x, y, 1, 1}, rgb(0xffffff, std::uint8_t(v * 90 / 255))); });
}

void EditorView::draw_overlay3d(UiCanvas& cv, double t) const {
    cv.clear_transparent();
    const int ox = view3d_rect_.x, oy = view3d_rect_.y;
    const int thick = std::max(1, s_);
    // Outline of a rectangle of cells (rows r0..r1, lanes l0..l1) on their
    // top surfaces; the front edge at each lane's own height.
    auto outline = [&](std::size_t r0, std::size_t l0, std::size_t rows, std::size_t lanes, Rgba c, int w) {
        const std::size_t r1 = r0 + rows, l1 = l0 + lanes;
        auto edge = [&](float ax, float ay, float az, float bx, float by, float bz) {
            float x0, y0, x1, y1;
            if (to_screen3d(ax, ay, az, x0, y0) && to_screen3d(bx, by, bz, x1, y1)) {
                cv.line(int(x0) - ox, int(y0) - oy, int(x1) - ox, int(y1) - oy, c, w);
            }
        };
        for (std::size_t lane = l0; lane < l1; ++lane) {
            const float x0 = float(lane) - float(kRoadLanes) * 0.5f, x1 = x0 + 1.0f;
            const float zf = float(r0) + kProductRoadCellDepthOffset;
            const float zb = float(r1) + kProductRoadCellDepthOffset;
            edge(x0, cell_top3d(r0, lane), zf, x1, cell_top3d(r0, lane), zf);                        // front
            edge(x0, cell_top3d(r1 - 1, lane), zb, x1, cell_top3d(r1 - 1, lane), zb);                // back
        }
        for (std::size_t row = r0; row < r1; ++row) {
            const float z0 = float(row) + kProductRoadCellDepthOffset, z1 = z0 + 1.0f;
            const float xl = float(l0) - float(kRoadLanes) * 0.5f, xr = float(l1) - float(kRoadLanes) * 0.5f;
            edge(xl, cell_top3d(row, l0), z0, xl, cell_top3d(row, l0), z1);                         // left
            edge(xr, cell_top3d(row, l1 - 1), z0, xr, cell_top3d(row, l1 - 1), z1);                 // right
        }
    };
    if (show_grid) draw_grid3d(cv);
    {
        // The road's end, as the 2D grid marks it: a dashed line across the
        // lanes where the last row ends, and END at its left.
        const float z = float(doc_.rows()) + kProductRoadCellDepthOffset;
        const float left = -float(kRoadLanes) * 0.5f;
        constexpr int kDashes = 14;
        for (int k = 0; k < kDashes; k += 2) {
            const float xa = left + float(kRoadLanes) * float(k) / float(kDashes);
            const float xb = left + float(kRoadLanes) * float(k + 1) / float(kDashes);
            float ax, ay, bx, by;
            if (to_screen3d(xa, 0.0f, z, ax, ay) && to_screen3d(xb, 0.0f, z, bx, by)) {
                cv.line(int(ax) - ox, int(ay) - oy, int(bx) - ox, int(by) - oy, kAccent2, thick + 1);
            }
        }
        float ex, ey;
        if (to_screen3d(left, 0.0f, z, ex, ey)) {
            const int tx = int(ex) - ox - UiCanvas::text_width("END", s_) - 4 * s_;
            const int ty = int(ey) - oy - 4 * s_;
            if (tx >= 0 && ty >= 0 && ty + 8 * s_ < cv.height()) cv.text(tx, ty, "END", kAccent2, s_);
        }
    }
    {
        // The ship's start: a chevron on its cell's top, pointing ahead.
        const CellPos start = start_cell();
        if (start.row < doc_.rows()) {
            const float xc = float(start.lane) - float(kRoadLanes) * 0.5f + 0.5f;
            const float zc = float(start.row) + kProductRoadCellDepthOffset + 0.5f;
            const float y = cell_top3d(start.row, start.lane) + 0.01f;
            const auto half = [&](float dx, Rgba c, float grow) {
                const float px[3] = {xc, xc + dx * (0.32f + grow), xc};
                const float pz[3] = {zc + 0.38f + grow, zc - 0.3f - grow, zc - 0.08f - grow};
                float xs[3], ys[3];
                for (int k = 0; k < 3; ++k) {
                    if (!to_screen3d(px[k], y, pz[k], xs[k], ys[k])) return;
                    xs[k] -= float(ox);
                    ys[k] -= float(oy);
                }
                cv.fill_convex(xs, ys, 3, c);
            };
            half(-1.0f, rgb(0x000000, 150), 0.05f);
            half(1.0f, rgb(0x000000, 150), 0.05f);
            half(-1.0f, rgb(0x6fff9a, 230), 0.0f);
            half(1.0f, rgb(0x6fff9a, 230), 0.0f);
        }
    }
    if (painting_ghost()) draw_ghost3d(cv);
    if (has_selection_) {
        const double pulse = 0.5 + 0.5 * std::sin(t * 4.0);
        outline(selection_.row, selection_.lane, selection_.rows, selection_.lanes,
                rgb(0xff4fd8, std::uint8_t(180 + 75 * pulse)), thick);
    }
    if (hover_valid_ && !(hover_.row == cursor_.row && hover_.lane == cursor_.lane)) {
        outline(hover_.row, hover_.lane, 1, 1, rgb(0xf2f2ff, 200), thick);
    }
    const double pulse = 0.5 + 0.5 * std::sin(t * 5.0);
    outline(cursor_.row, cursor_.lane, 1, 1, rgb(0x3fd0ff, std::uint8_t(170 + 85 * pulse)), thick + 1);
}

} // namespace skyroads
