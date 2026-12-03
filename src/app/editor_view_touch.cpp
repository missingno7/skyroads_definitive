// The track editor laid out for fingers (EditorView::set_touch). Every key's
// work has a button: the tools down the left, the edits that need a
// selection or the clipboard along the bottom, and the brush, the level's
// settings and its colours on the pages of a side panel that a finger
// scrolls. One finger draws on the grid; two fingers scroll and pinch.
#include "editor_view.hpp"
#include "editor_view_style.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace skyroads {

using namespace editor_style;

namespace {

// The part of `r` inside `clip` (empty when none).
UiRect intersect(UiRect r, UiRect clip) {
    const int x0 = std::max(r.x, clip.x), y0 = std::max(r.y, clip.y);
    const int x1 = std::min(r.x + r.w, clip.x + clip.w), y1 = std::min(r.y + r.h, clip.y + clip.h);
    return {x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

const char* const kPanelNames[3] = {"BRUSH", "LEVEL", "COLOURS"};

} // namespace

void EditorView::layout_touch(int width, int height) {
    const int target = std::max(touch_target_, 24);
    // Text as large as the launcher's by touch; buttons at least a finger.
    s_ = std::max(1, std::min(height / 360, std::max(1, target / 40)));
    const int s = s_;
    const int t = std::max(target, 20 * s);
    top_ = {0, 0, width, t};
    bottom_ = {0, height - t, width, t};
    const int strip = std::max(12 * s, t / 2);
    status_bar_ = {0, bottom_.y - strip, width, strip};
    const int body_y = top_.h;
    const int body_h = std::max(1, status_bar_.y - body_y);
    const int rail_w = std::max(t * 3 / 2, UiCanvas::text_width("SELECT", s) + 8 * s);
    tools_ = {0, body_y, rail_w, body_h};
    const int tab_w = UiCanvas::text_width(kPanelNames[2], s) + 12 * s;
    const int panel_w = std::min(width / 3, std::max(3 * tab_w, 4 * touch_row() + 8 * s));
    right_ = {width - panel_w, body_y, panel_w, body_h};
    panel_tabs_ = {right_.x, right_.y, right_.w, std::min(t, body_h / 3)};
    panel_body_ = {right_.x, panel_tabs_.y + panel_tabs_.h, right_.w, std::max(1, right_.h - panel_tabs_.h)};
    grid_area_ = {tools_.w, body_y, std::max(1, right_.x - tools_.w), body_h};
    preview_ = {};  // no live preview pane: 3D VIEW edits in the game's view instead
}

void EditorView::draw_touch(UiCanvas& cv, double t) {
    const int s = s_;
    cv.vertical_gradient({0, 0, cv.width(), cv.height()}, kBgTop, kBgBottom);
    if (view3d_) {
        // The shell draws the road here through the game's renderer.
        cv.fill(view3d_rect_, rgb(0x000000));
        cv.frame({view3d_rect_.x - 1, view3d_rect_.y - 1, view3d_rect_.w + 2, view3d_rect_.h + 2},
                 with_alpha(kAccent, 90), 1);
        cv.text_clipped(view3d_rect_.x, view3d_rect_.y - 12 * s,
                        "3D  row " + std::to_string(std::lround(std::max(0.0, camera_row_))) +
                            "  two fingers move",
                        kDim, s, view3d_rect_.w);
    } else {
        draw_grid(cv, t);
    }
    draw_minimap(cv);
    draw_rail_touch(cv);
    draw_panel_touch(cv, t);
    draw_top_bar_touch(cv);
    cv.fill(status_bar_, rgb(0x000000, 170));
    cv.fill({status_bar_.x, status_bar_.y, status_bar_.w, s}, with_alpha(kAccent, 70));
    // The whole strip steps to the next problem.
    draw_status_line(cv, status_bar_, status_bar_.y + (status_bar_.h - 7 * s) / 2,
                     {0, status_bar_.y, 0, status_bar_.h}, t);
    draw_bottom_touch(cv);
    if (field_ != Field::None) draw_field_banner(cv, t);
}

void EditorView::draw_top_bar_touch(UiCanvas& cv) {
    const int s = s_;
    cv.fill(top_, rgb(0x000000, 150));
    cv.fill({0, top_.y + top_.h - s, top_.w, s}, with_alpha(kAccent, 90));
    const int g = std::max(2, top_.h / 16);
    const int bh = top_.h - 2 * g;
    const auto width_of = [&](const std::string& label) {
        return std::max(bh, UiCanvas::text_width(label, s) + 12 * s);
    };
    int x = g;
    x += button(cv, {x, g, width_of("BACK"), bh}, "BACK", false, Action::Command,
                int(EditorCommand::Kind::Quit)) + g;
    if (has_previous_map_ || has_next_map_) {
        button(cv, {x, g, bh, bh}, "<", false, Action::Command, int(EditorCommand::Kind::PreviousMap),
               has_previous_map_);
        x += bh + g;
        button(cv, {x, g, bh, bh}, ">", false, Action::Command, int(EditorCommand::Kind::NextMap), has_next_map_);
        x += bh + g;
    }

    struct Item {
        std::string label;
        Action action;
        int arg;
        bool enabled;
    };
    const Item items[] = {
        {"UNDO", Action::Undo, 0, doc_.can_undo()},
        {"REDO", Action::Redo, 0, doc_.can_redo()},
        {view3d_ ? "2D VIEW" : "3D VIEW", Action::View3D, 0, true},
        {"PLAY", Action::Command, int(EditorCommand::Kind::Playtest), true},
        {"PLAY HERE", Action::PlayHere, 0, true},
        {"SAVE", Action::Command, int(EditorCommand::Kind::Save), true},
    };
    int rx = top_.w - g;
    for (int i = int(sizeof(items) / sizeof(items[0])) - 1; i >= 0; --i) {
        const int w = width_of(items[i].label);
        rx -= w;
        button(cv, {rx, g, w, bh}, items[i].label, false, items[i].action, items[i].arg, items[i].enabled);
        rx -= g;
    }

    // The map's name: a tap renames it.
    const int room = rx - g - x;
    if (room > 4 * s) {
        const std::string name = doc_.road().name.empty() ? std::string("untitled") : doc_.road().name;
        cv.text_clipped(x + 2 * s, (top_.h - 7 * s) / 2, name + (doc_.dirty() ? " *" : ""),
                        doc_.dirty() ? kWarn : kText, s, room - 4 * s);
        hit({x, g, room, bh}, Action::NameEdit);
    }
}

void EditorView::draw_rail_touch(UiCanvas& cv) {
    const int s = s_;
    const UiRect p = tools_;
    cv.fill(p, with_alpha(kPanel, 235));
    cv.fill({p.x + p.w - s, p.y, s, p.h}, kPanelEdge);
    const int g = std::max(2, touch_target_ / 16);
    constexpr int kRows = 6;  // five tools and the zoom pair
    const int bh = std::max(10 * s, std::min(touch_target_, (p.h - (kRows + 1) * g) / kRows));
    const int x = p.x + g, w = p.w - 2 * g;
    const char* const labels[5] = {"PAINT", "SELECT", "FILL", "PICK", "ERASE"};
    int y = p.y + g;
    for (int i = 0; i < 5; ++i) {
        button(cv, {x, y, w, bh}, labels[i], int(tool_) == i, Action::Tool, i);
        y += bh + g;
    }
    const int half = (w - g) / 2;
    button(cv, {x, y, half, bh}, "-", false, Action::ZoomOut, 0, zoom_ > 0);
    button(cv, {x + half + g, y, w - half - g, bh}, "+", false, Action::ZoomIn, 0, zoom_ < kZoomCount - 1);
}

void EditorView::draw_panel_touch(UiCanvas& cv, double t) {
    const int s = s_;
    const UiRect p = right_;
    cv.fill(p, with_alpha(kPanel, 235));
    cv.fill({p.x, p.y, s, p.h}, kPanelEdge);
    const int g = std::max(2, touch_target_ / 16);
    const int tab_w = (panel_tabs_.w - 4 * g) / 3;
    for (int i = 0; i < 3; ++i) {
        button(cv, {panel_tabs_.x + g + i * (tab_w + g), panel_tabs_.y + g, tab_w, panel_tabs_.h - 2 * g},
               kPanelNames[i], int(panel_) == i, Action::PanelTab, i);
    }

    // The page, scrolled by a finger: drawn and tapped only where it shows.
    const std::size_t first_hit = hits_.size();
    const int pad = 2 * g;
    const int bar = 3 * s;  // room for the scroll bar
    const int x0 = panel_body_.x + pad, w = panel_body_.w - 2 * pad - bar;
    const int top = panel_body_.y + pad - panel_scroll_;
    cv.set_clip(panel_body_);
    int end = top;
    switch (panel_) {
    case Panel::Brush: end = draw_brush_page(cv, x0, top, w); break;
    case Panel::Level: end = draw_level_page(cv, x0, top, w, t); break;
    case Panel::Colours: end = draw_colours_page(cv, x0, top, w); break;
    }
    cv.clear_clip();
    panel_content_h_ = end - top + 2 * pad;
    clamp_panel_scroll();
    for (std::size_t i = first_hit; i < hits_.size();) {
        hits_[i].rect = intersect(hits_[i].rect, panel_body_);
        if (hits_[i].rect.w <= 0 || hits_[i].rect.h <= 0) hits_.erase(hits_.begin() + std::ptrdiff_t(i));
        else ++i;
    }
    if (panel_content_h_ > panel_body_.h) {
        const int track = panel_body_.h - 2 * g;
        const int thumb = std::max(8 * s, track * panel_body_.h / panel_content_h_);
        const int pos = (track - thumb) * panel_scroll_ / std::max(1, panel_content_h_ - panel_body_.h);
        cv.fill({p.x + p.w - bar - s, panel_body_.y + g + pos, 2 * s, thumb}, with_alpha(kAccent, 150));
    }
}

int EditorView::draw_brush_page(UiCanvas& cv, int x0, int y, int w) {
    const int s = s_;
    const int row = touch_row();
    const int g = 2 * s;
    const int half = (w - g) / 2;
    const auto header = [&](const std::string& title, Action toggle, bool on) {
        // A header with a box: whether the brush sets that part at all.
        const int hh = std::max(12 * s, touch_target_ / 2);
        cv.fill({x0 - 2 * s, y, w + 4 * s, hh}, kHeader);
        cv.text(x0, y + (hh - 7 * s) / 2, title, kAccent, s);
        if (toggle != Action::None) {
            const int b = 8 * s;
            const UiRect box{x0 + w - b - s, y + (hh - b) / 2, b, b};
            cv.frame(box, on ? kAccent : kFaint, std::max(1, s / 2));
            if (on) cv.fill({box.x + 2 * s, box.y + 2 * s, box.w - 4 * s, box.h - 4 * s}, kAccent);
            hit({x0, y, w, hh}, toggle);
        }
        y += hh + g;
    };

    header("STRUCTURE", Action::BrushStructureToggle, brush_.set_structure);
    for (std::size_t i = 0; i < kCellStructureCount; ++i) {
        structure_button(cv, {x0 + int(i % 2) * (half + g), y + int(i / 2) * (row + g), half, row}, i, false);
    }
    y += int((kCellStructureCount + 1) / 2) * (row + g) + g;

    const auto swatches = [&](bool top) {
        constexpr int kColumns = 4;
        const int sw = (w - (kColumns - 1) * g) / kColumns;
        for (int i = 0; i < 16; ++i) {
            const UiRect r{x0 + (i % kColumns) * (sw + g), y + (i / kColumns) * (row + g), sw, row};
            const bool active = top ? (brush_.set_roof && brush_.roof == i) : (brush_.set_slab && brush_.slab == i);
            const int gx = r.x + (r.w - 8 * s) / 2, gy = r.y + (r.h - 8 * s) / 2;
            if (!top && i == 0) {
                cv.fill(r, kGridBg);
                cv.text(gx, gy, std::string(1, kGlyphHole), kFaint, s);
            } else {
                const Rgba c = pal(top && i == 0 ? kWallColour : std::uint8_t(i));
                cv.fill(r, c);
                char glyph = 0;
                if (top && i == 0) glyph = 'D';
                else if (is_special_colour(std::uint8_t(i))) glyph = effect_glyph(surface_effect(std::uint8_t(i)));
                if (glyph) cv.text(gx, gy, std::string(1, glyph), luminance(c) > 120 ? rgb(0x000000) : rgb(0xffffff), s);
            }
            if (active) cv.frame({r.x - s, r.y - s, r.w + 2 * s, r.h + 2 * s}, kText, s);
            hit(r, top ? Action::TopColour : Action::DeckColour, i);
        }
        y += 4 * (row + g) + g;
    };
    header("DECK COLOUR", Action::BrushDeckToggle, brush_.set_slab);
    swatches(false);
    header("TOP COLOUR", Action::BrushTopToggle, brush_.set_roof);
    swatches(true);

    header("SURFACES", Action::None, false);
    const auto& surfaces = special_surface_catalog();
    for (std::size_t k = 0; k < surfaces.size(); ++k) {
        const auto& info = surfaces[k];
        const UiRect r{x0 + int(k % 2) * (half + g), y + int(k / 2) * (row + g), half, row};
        const bool active = brush_.set_slab && brush_.slab == info.colour;
        cv.fill(r, active ? mix(kButtonHot, kAccent, 70) : kButton);
        if (active) cv.frame(r, kAccent, 1);
        const Rgba c = pal(info.colour);
        const UiRect chip{r.x + 2 * s, r.y + (r.h - 10 * s) / 2, 12 * s, 10 * s};
        cv.fill(chip, c);
        cv.text(chip.x + 2 * s, chip.y + s, std::string(1, effect_glyph(info.effect)),
                luminance(c) > 120 ? rgb(0x000000) : rgb(0xffffff), s);
        const int tx = chip.x + chip.w + 3 * s;
        cv.text_clipped(tx, r.y + (r.h - 7 * s) / 2, info.name, active ? kText : kDim, s, r.x + r.w - tx);
        hit(r, Action::Special, info.colour);
    }
    y += int((surfaces.size() + 1) / 2) * (row + g) + g;

    header("BRUSH", Action::None, false);
    {
        const std::uint16_t sample = brush_.apply(0);
        const UiRect r{x0, y, 24 * s, 16 * s};
        cv.fill(r, kGridBg);
        const RoadCellFields f = decode_cell(sample);
        if (f.slab && tool_ != Tool::Erase) cv.fill(r, pal(f.slab));
        const CellPaletteRoles roles = cell_palette_roles(sample);
        if (roles.top != kNoPaletteEntry && tool_ != Tool::Erase) {
            cv.fill({r.x + 3 * s, r.y + 3 * s, r.w - 6 * s, r.h - 7 * s}, pal(roles.top));
            cv.fill({r.x + 3 * s, r.y + r.h - 4 * s, r.w - 6 * s, s}, pal(roles.front));
        }
        cv.frame(r, kFaint, 1);
        std::string d;
        if (tool_ == Tool::Erase) {
            d = "erase";
        } else {
            if (brush_.set_structure) d += structure_name(std::uint8_t(brush_.structure));
            if (brush_.set_slab) d += (d.empty() ? "" : " ") + std::string("deck ") + std::to_string(brush_.slab);
            if (brush_.set_roof) d += (d.empty() ? "" : " ") + std::string("top ") + std::to_string(brush_.roof);
            if (d.empty()) d = "(nothing)";
        }
        cv.text_clipped(r.x + r.w + 4 * s, y + 4 * s, d, kDim, s, w - r.w - 4 * s);
        y += r.h + g;
    }
    return y;
}

int EditorView::draw_level_page(UiCanvas& cv, int x0, int y, int w, double t) {
    const int s = s_;
    const int row = touch_row();
    const int g = 2 * s;
    const auto label = [&](const std::string& text, Rgba colour) {
        cv.text_clipped(x0, y, text, colour, s, w);
        y += 11 * s;
    };
    const auto blink = [&] { return (int(t * 2) % 2) ? "_" : ""; };

    label("NAME", kAccent);
    {
        const UiRect r{x0, y, w, row};
        const bool editing = field_ == Field::Name;
        cv.fill(r, editing ? rgb(0x000000) : rgb(0x0a0c26));
        cv.frame(r, editing ? kAccent : kPanelEdge, 1);
        const std::string name = doc_.road().name.empty() ? std::string("untitled") : doc_.road().name;
        cv.text_clipped(r.x + 3 * s, r.y + (r.h - 7 * s) / 2, editing ? field_text_ + blink() : name, kText, s,
                        r.w - 6 * s);
        hit(r, Action::NameEdit);
        y += row + g;
    }

    const LevelConfig& c = doc_.road().config;
    const std::uint16_t values[3] = {c.gravity, c.fuel_distance, c.oxygen_time};
    const Field fields[3] = {Field::Gravity, Field::Fuel, Field::Oxygen};
    const int lo[3] = {kEditorGravityMin, kEditorFuelMin, kEditorOxygenMin};
    const int hi[3] = {kEditorGravityMax, kEditorFuelMax, kEditorOxygenMax};
    for (int i = 0; i < 3; ++i) {
        label(kConfigNames[i], kDim);
        const UiRect minus{x0, y, row, row};
        const UiRect plus{x0 + w - row, y, row, row};
        const UiRect val{minus.x + row + g, y, plus.x - g - (minus.x + row + g), row};
        button(cv, minus, "-", false, Action::ConfigMinus, i);
        button(cv, plus, "+", false, Action::ConfigPlus, i);
        const bool editing = field_ == fields[i];
        cv.fill(val, editing ? rgb(0x000000) : rgb(0x0a0c26));
        cv.frame(val, editing ? kAccent : kPanelEdge, 1);
        const std::string text = editing ? field_text_ + blink() : std::to_string(values[i]);
        const bool out_of_range = values[i] < lo[i] || values[i] > hi[i];
        cv.text(val.x + (val.w - UiCanvas::text_width(text, s)) / 2, val.y + (val.h - 7 * s) / 2, text,
                out_of_range && !editing ? kWarn : kText, s);
        hit(val, Action::ConfigEdit, i);  // a tap types a value
        y += row + g;
    }
    label(std::to_string(doc_.rows()) + " rows", doc_.rows() > kOriginalMaxRoadRows ? kWarn : kFaint);
    y += g;

    if (!background_label_.empty()) {
        label("BACKGROUND", kAccent);
        const int bw = std::max(row, UiCanvas::text_width("CHANGE", s) + 8 * s);
        cv.text_clipped(x0, y + (row - 7 * s) / 2, background_label_, kDim, s, w - bw - g);
        button(cv, {x0 + w - bw, y, bw, row}, "CHANGE", false, Action::Command,
               int(EditorCommand::Kind::Background));
        y += row + g;
    }

    label("SHOW", kAccent);
    const char* const names[4] = {"GRID", "ROWS", "EFFECTS", "BLOCKS"};
    const bool on[4] = {show_grid, show_row_numbers, show_specials, show_structures};
    const int half = (w - g) / 2;
    for (int i = 0; i < 4; ++i) {
        button(cv, {x0 + (i % 2) * (half + g), y + (i / 2) * (row + g), half, row}, names[i], on[i],
               Action::Overlay, i);
    }
    y += 2 * (row + g);
    return y;
}

int EditorView::draw_colours_page(UiCanvas& cv, int x0, int y, int w) {
    const int s = s_;
    const int row = touch_row();
    const int g = 2 * s;
    cv.text(x0, y, "COLOUR " + std::to_string(palette_index_), kAccent, s);
    y += 11 * s;
    constexpr int kColumns = 8;
    const int sw = (w - (kColumns - 1) * g) / kColumns;
    const int sh = std::max(10 * s, sw * 3 / 4);
    for (int i = 0; i < int(kRoadsPaletteColorCount); ++i) {
        const UiRect r{x0 + (i % kColumns) * (sw + g), y + (i / kColumns) * (sh + g), sw, sh};
        cv.fill(r, pal(std::uint8_t(i)));
        if (is_base_palette_entry(std::uint8_t(i))) {
            cv.fill({r.x, r.y, std::max(1, 2 * s), std::max(1, s)}, rgb(0xffffff, 170));
        }
        if (i == palette_index_) cv.frame({r.x - s, r.y - s, r.w + 2 * s, r.h + 2 * s}, kText, s);
        hit(r, Action::PaletteEntry, i);
    }
    y += int((kRoadsPaletteColorCount + kColumns - 1) / kColumns) * (sh + g) + g;

    const std::uint8_t e = palette_index_;
    const VgaColor c = doc_.road().palette[e];
    std::string role = palette_entry_role(e);
    if (is_special_colour(e) && e < 16) role += " - fixed";
    cv.text_clipped(x0, y, role, kDim, s, w);
    y += 11 * s;

    const char* const names[3] = {"R", "G", "B"};
    const std::uint8_t vals[3] = {c.red, c.green, c.blue};
    const Rgba tints[3] = {rgb(0xff5f5f), rgb(0x6fff9a), rgb(0x5fa8ff)};
    const int value_w = UiCanvas::text_width("63", s) + 2 * s;
    for (int ch = 0; ch < 3; ++ch) {
        cv.text(x0, y + (row - 7 * s) / 2, names[ch], tints[ch], s);
        const UiRect minus{x0 + 10 * s, y, row, row};
        const UiRect plus{x0 + w - value_w - row, y, row, row};
        const UiRect bar{minus.x + row + g, y + row / 4, plus.x - g - (minus.x + row + g), row / 2};
        button(cv, minus, "-", false, Action::ChannelMinus, ch);
        button(cv, plus, "+", false, Action::ChannelPlus, ch);
        cv.fill(bar, rgb(0x05061a));
        cv.fill({bar.x, bar.y, bar.w * vals[ch] / 63, bar.h}, with_alpha(tints[ch], 200));
        cv.frame(bar, kPanelEdge, 1);
        // The slider takes the finger's whole row height.
        hit({bar.x, y, bar.w, row}, Action::ChannelBar, ch);
        cv.text(plus.x + plus.w + 2 * s, y + (row - 7 * s) / 2, std::to_string(vals[ch]), kText, s);
        y += row + g;
    }
    const int bw = (w - 2 * g) / 3;
    button(cv, {x0, y, bw, row}, derive_shades ? "AUTO" : "MANUAL", derive_shades, Action::DeriveToggle);
    button(cv, {x0 + bw + g, y, bw, row}, "SHADE", false, Action::DeriveAll);
    button(cv, {x0 + 2 * (bw + g), y, w - 2 * (bw + g), row}, "RESET", false, Action::PaletteRestore);
    y += row + g;
    return y;
}

void EditorView::draw_bottom_touch(UiCanvas& cv) {
    cv.fill(bottom_, rgb(0x000000, 170));
    const int g = std::max(2, bottom_.h / 16);
    struct Item {
        const char* label;
        Action action;
        bool enabled;
    };
    const Item items[] = {
        {has_selection_ ? "DESELECT" : "SELECT ALL", has_selection_ ? Action::Deselect : Action::SelectAll, true},
        {"COPY", Action::Copy, true},
        {"CUT", Action::Cut, true},
        {"PASTE", Action::Paste, !doc_.clipboard().empty()},
        {"DUPLICATE", Action::Duplicate, true},
        {"INSERT ROWS", Action::InsertRows, true},
        {"DELETE ROWS", Action::DeleteRows, doc_.rows() > 1},
        {"CLEAR", Action::Clear, true},
    };
    constexpr int kItems = int(sizeof(items) / sizeof(items[0]));
    const int bw = (bottom_.w - (kItems + 1) * g) / kItems;
    for (int i = 0; i < kItems; ++i) {
        button(cv, {g + i * (bw + g), bottom_.y + g, bw, bottom_.h - 2 * g}, items[i].label, false, items[i].action,
               0, items[i].enabled);
    }
}

// While a name or a value is typed, it is shown at the top, where an
// on-screen keyboard (which covers the lower part) leaves it in view.
void EditorView::draw_field_banner(UiCanvas& cv, double t) {
    const int s = s_;
    const UiRect bar = top_;
    hit(bar, Action::None);  // nothing under the banner takes a tap
    cv.fill(bar, rgb(0x0a0c26));
    cv.fill({0, bar.y + bar.h - s, bar.w, s}, kAccent);
    const int g = std::max(2, bar.h / 16);
    const char* const names[5] = {"", "GRAVITY", "FUEL", "OXYGEN", "NAME"};  // by Field
    int x = 8 * s;
    x += cv.text(x, (bar.h - 7 * s) / 2, names[int(field_)], kAccent, s) + 6 * s;
    const int dw = std::max(bar.h - 2 * g, UiCanvas::text_width("DONE", s) + 12 * s);
    const UiRect done{bar.w - g - dw, g, dw, bar.h - 2 * g};
    field_rect_ = {x, g, std::max(1, done.x - g - x), bar.h - 2 * g};
    cv.fill(field_rect_, rgb(0x000000));
    cv.frame(field_rect_, kAccent, 1);
    const std::string shown = field_text_ + ((int(t * 2) % 2) ? "_" : " ");
    cv.text_clipped(field_rect_.x + 3 * s, field_rect_.y + (field_rect_.h - 7 * s) / 2, shown, kText, s,
                    field_rect_.w - 6 * s);
    // A tap commits the field first; one on the field opens it again.
    if (field_ == Field::Name) hit(field_rect_, Action::NameEdit);
    else hit(field_rect_, Action::ConfigEdit, int(field_) - int(Field::Gravity));
    button(cv, done, "DONE", true, Action::FieldDone);
}

} // namespace skyroads
