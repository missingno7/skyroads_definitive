// Editor view interaction tests (no SDL, no game data).
#include <array>
#include <iostream>
#include <string>

#include "editor_view.hpp"

using namespace skyroads;

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

using K = EditorInput::Kind;
using Key = EditorInput::Key;

float cx(const UiRect& r) { return float(r.x + r.w / 2); }
float cy(const UiRect& r) { return float(r.y + r.h / 2); }

bool inside(const UiRect& inner, const UiCanvas& cv) {
    return inner.x >= 0 && inner.y >= 0 && inner.x + inner.w <= cv.width() && inner.y + inner.h <= cv.height() &&
           inner.w > 0 && inner.h > 0;
}

} // namespace

int main() {
    // Draws at many sizes without leaving the canvas.
    for (const auto& sz : {std::pair<int, int>{640, 400}, {800, 600}, {1280, 720}, {1280, 800}, {1920, 1080},
                           {2560, 1440}, {3840, 2160}}) {
        EditorView v;
        UiCanvas cv;
        cv.resize(sz.first, sz.second);
        v.draw(cv, 1.5);
        check(inside(v.preview_rect(), cv), "preview rect inside canvas at " + std::to_string(sz.first));
        check(inside(v.cell_rect(0, 0), cv) && inside(v.cell_rect(0, 6), cv), "grid inside canvas");
    }

    EditorView v(EditorDocument(EditorDocument::blank_road(50)));
    UiCanvas cv;
    cv.resize(1280, 800);
    v.draw(cv, 0);
    EditorDocument& d = v.document();
    const RoadDocument base = d.road();

    // A drag paint over three cells is one undo step.
    CellBrush brush;
    brush.set_slab = true;
    brush.slab = 9;
    v.set_brush(brush);
    const UiRect a = v.cell_rect(5, 0), b = v.cell_rect(5, 2);
    v.handle(EditorInput::pointer(K::PointerDown, cx(a), cy(a)));
    v.handle(EditorInput::pointer(K::PointerMotion, cx(b), cy(b)));
    v.handle(EditorInput::pointer(K::PointerUp, cx(b), cy(b)));
    check(d.cell(5, 0) == 9 && d.cell(5, 1) == 9 && d.cell(5, 2) == 9, "drag paint");
    check(d.undo_depth() == 1, "drag paint is one step");
    v.handle(EditorInput::character('z', false, true));
    check(d.road() == base, "ctrl+z undoes the stroke");
    v.handle(EditorInput::character('y', false, true));
    check(d.cell(5, 1) == 9, "ctrl+y redoes");
    v.handle(EditorInput::character('z', false, true));

    // Original editor keys act on the cursor cell.
    v.set_cursor({7, 3});
    v.handle(EditorInput::character('3'));
    check(decode_cell(d.cell(7, 3)).structure == 2, "key 3 = wall");
    v.handle(EditorInput::character('q', true));  // Q: roof colour 9
    check(decode_cell(d.cell(7, 3)).roof == 9, "shift+q = supplies top");
    v.handle(EditorInput::character(' ', true));
    check(decode_cell(d.cell(7, 3)).roof == 0, "shift+space clears top");
    v.handle(EditorInput::character('t'));
    check(decode_cell(d.cell(7, 3)).slab == 12, "t = burning deck");
    v.handle(EditorInput::character('1'));
    check(d.cell(7, 3) == 12, "key 1 = slab only");
    const std::uint16_t g = d.road().config.gravity;
    v.handle(EditorInput::character('=', true));
    check(d.road().config.gravity == g + 1, "+ raises gravity");
    v.handle(EditorInput::character(']'));
    v.handle(EditorInput::character(']', true));
    check(d.road().config.fuel_distance == base.config.fuel_distance + 1 &&
              d.road().config.oxygen_time == base.config.oxygen_time + 1,
          "] fuel, } oxygen");
    while (d.undo()) {
    }
    check(d.road() == base, "undo all key edits");

    // Selection + fill via keys, Ins/Del rows.
    v.set_cursor({2, 1});
    v.handle(EditorInput::key_press(Key::Up, true));
    v.handle(EditorInput::key_press(Key::Right, true));
    check(v.has_selection() && v.selection() == CellRect{2, 1, 2, 2}, "shift+arrows select");
    v.handle(EditorInput::character('w'));
    check(d.cell(2, 1) == 10 && d.cell(3, 2) == 10 && d.undo_depth() == 1, "colour key fills selection");
    v.handle(EditorInput::key_press(Key::Insert));
    check(d.rows() == 52, "insert rows of the selection");
    v.handle(EditorInput::key_press(Key::Escape));
    check(!v.has_selection(), "escape clears selection");
    v.handle(EditorInput::key_press(Key::Delete));
    check(d.rows() == 51, "delete row");
    while (d.undo()) {
    }
    check(d.road() == base, "undo rows");

    // Copy / paste through the keyboard.
    v.set_selection({0, 2, 2, 3});
    v.handle(EditorInput::character('c', false, true));
    v.clear_selection();
    v.set_cursor({20, 0});
    v.handle(EditorInput::character('v', false, true));
    check(d.cell(20, 0) == base.rows[0][2] && d.cell(21, 2) == base.rows[1][4], "ctrl+c / ctrl+v");
    d.undo();

    // Commands.
    v.set_cursor({12, 3});
    EditorCommand c = v.handle(EditorInput::key_press(Key::Enter));
    check(c.kind == EditorCommand::Kind::Playtest && c.row == 0, "enter = playtest from start");
    c = v.handle(EditorInput::key_press(Key::Enter, true));
    check(c.kind == EditorCommand::Kind::Playtest && c.row == 12, "shift+enter = playtest from cursor");
    check(v.handle(EditorInput::key_press(Key::F6)).kind == EditorCommand::Kind::Preview3D, "F6 preview");
    check(v.handle(EditorInput::character('s', false, true)).kind == EditorCommand::Kind::Save, "ctrl+s");
    check(v.handle(EditorInput::character('s', true, true)).kind == EditorCommand::Kind::Save, "ctrl+shift+s saves too");
    check(v.handle(EditorInput::key_press(Key::F10)).kind == EditorCommand::Kind::Save, "F10 save");
    check(v.handle(EditorInput::character('e', false, true)).kind == EditorCommand::Kind::None, "ctrl+e does nothing");
    v.clear_selection();
    check(v.handle(EditorInput::key_press(Key::Escape)).kind == EditorCommand::Kind::Quit, "escape quits");

    // Tools: fill drag, pick with the right button, erase.
    v.set_tool(EditorView::Tool::Fill);
    v.draw(cv, 0.1);
    const UiRect f0 = v.cell_rect(30, 1), f1 = v.cell_rect(32, 3);
    v.handle(EditorInput::pointer(K::PointerDown, cx(f0), cy(f0)));
    v.handle(EditorInput::pointer(K::PointerMotion, cx(f1), cy(f1)));
    v.handle(EditorInput::pointer(K::PointerUp, cx(f1), cy(f1)));
    check(d.cell(30, 1) == 9 && d.cell(32, 3) == 9 && d.undo_depth() == 1, "fill drag");
    d.set_cell(31, 5, 0x0473);
    const UiRect pr = v.cell_rect(31, 5);
    v.handle(EditorInput::pointer(K::PointerDown, cx(pr), cy(pr), 3));
    check(v.brush().apply(0) == 0x0473, "right click picks");
    v.set_tool(EditorView::Tool::Erase);
    v.handle(EditorInput::pointer(K::PointerDown, cx(pr), cy(pr)));
    v.handle(EditorInput::pointer(K::PointerUp, cx(pr), cy(pr)));
    check(d.cell(31, 5) == 0, "erase");

    // Wheel scrolls, ctrl+wheel zooms.
    const std::size_t before = v.scroll_row();
    EditorInput wheel = EditorInput::pointer(K::Wheel, cx(v.cell_rect(1, 3)), cy(v.cell_rect(1, 3)));
    wheel.wheel_y = 3;
    v.handle(wheel);
    check(v.scroll_row() > before, "wheel scrolls forward");
    const int z = v.zoom();
    wheel.ctrl = true;
    v.handle(wheel);
    check(v.zoom() == z + 1, "ctrl+wheel zooms");

    // Painting past the end grows the road.
    v.set_tool(EditorView::Tool::Paint);
    v.set_zoom(0);
    v.draw(cv, 0.2);
    v.scroll_to_row(d.rows());
    v.draw(cv, 0.3);
    const std::size_t rows = d.rows();
    const UiRect past = v.cell_rect(rows + 2, 3);
    if (inside(past, cv)) {
        v.handle(EditorInput::pointer(K::PointerDown, cx(past), cy(past)));
        v.handle(EditorInput::pointer(K::PointerUp, cx(past), cy(past)));
        check(d.rows() == rows + 3, "painting past the end grows the road");
    }

    v.draw(cv, 0.4);

    // ---- 3D editing
    {
        EditorView e(EditorDocument(EditorDocument::blank_road(60)));
        UiCanvas c3;
        c3.resize(1280, 800);
        e.draw(c3, 0);
        e.set_cursor({20, 3});
        e.handle(EditorInput::key_press(Key::F7));
        check(e.view3d(), "F7 turns on 3D editing");
        e.draw(c3, 0.1);
        check(inside(e.view3d_rect(), c3), "3D view inside the canvas");
        check(e.camera_row() > 20.0 && e.camera_row() < 22.0, "3D starts with the cursor near the camera");
        // Every lane of the rows just ahead picks back to itself.
        int picked = 0;
        for (std::size_t row = 19; row <= 23; ++row) {
            for (std::size_t lane = 0; lane < kRoadLanes; ++lane) {
                float x = 0, y = 0;
                if (!e.cell_center3d(row, lane, x, y)) continue;
                CellPos p;
                check(e.cell_at3d(x, y, p) && p.row == row && p.lane == lane,
                      "3D pick row " + std::to_string(row) + " lane " + std::to_string(lane));
                ++picked;
            }
        }
        check(picked >= 21, "near rows are pickable in 3D");
        // A raised block is picked on its top, in front of the cell behind it.
        e.set_brush(CellBrush::word(0x0409));  // a full-height wall on a deck
        e.set_tool(EditorView::Tool::Paint);
        float wx = 0, wy = 0;
        check(e.cell_center3d(21, 3, wx, wy), "cell 21,3 visible");
        e.handle(EditorInput::pointer(K::PointerDown, wx, wy));
        e.handle(EditorInput::pointer(K::PointerUp, wx, wy));
        EditorDocument& ed = e.document();
        check(ed.cell(21, 3) == 0x0409, "painting with the mouse in 3D");
        float tx = 0, ty = 0;
        CellPos top;
        check(e.cell_center3d(21, 3, tx, ty) && e.cell_at3d(tx, ty, top) && top.row == 21 && top.lane == 3,
              "a wall is picked on its top");
        check(ed.can_undo(), "3D paint is undoable");
        ed.undo();
        check(ed.cell(21, 3) != 0x0409, "undo after 3D paint");
        // The wheel drives along the road; keys keep the cursor in view.
        const double before = e.camera_row();
        EditorInput wheel;
        wheel.kind = K::Wheel;
        wheel.wheel_y = 3;
        wheel.x = cx(e.view3d_rect());
        wheel.y = cy(e.view3d_rect());
        e.handle(wheel);
        check(e.camera_row() > before + 2.5, "wheel moves forward");
        // A middle drag down the view drives forward too, even over the sky.
        {
            const UiRect r = e.view3d_rect();
            const double start = e.camera_row();
            e.handle(EditorInput::pointer(K::PointerDown, cx(r), float(r.y + 4), 2));
            e.handle(EditorInput::pointer(K::PointerMotion, cx(r), float(r.y + 4 + r.h / 2), 2));
            e.handle(EditorInput::pointer(K::PointerUp, cx(r), float(r.y + 4 + r.h / 2), 2));
            check(e.camera_row() > start + 3.0, "middle drag moves along the road in 3D");
        }
        for (int i = 0; i < 15; ++i) e.handle(EditorInput::key_press(Key::Up));
        check(double(e.cursor().row) <= e.camera_row() + 2.5 + 1e-9 &&
                  double(e.cursor().row) >= e.camera_row() - 1.8 - 1e-9,
              "the camera follows the cursor");
        // The overlay outlines the cursor.
        UiCanvas overlay;
        overlay.resize(e.view3d_rect().w, e.view3d_rect().h);
        e.draw_overlay3d(overlay, 0.5);
        std::size_t drawn = 0;
        for (std::size_t i = 3; i < overlay.pixels().size(); i += 4) drawn += overlay.pixels()[i] >= 128 ? 1u : 0u;
        check(drawn > 20, "overlay outlines the cursor");
        e.handle(EditorInput::key_press(Key::F7));
        check(!e.view3d(), "F7 back to top-down");
    }
    // ---- touch layout
    // Phone and tablet screens (canvas pixels, the 48 dp target at their
    // densities): everything stays on the canvas.
    for (const auto& sz : {std::array<int, 3>{2340, 1080, 132}, {1600, 720, 96}, {1280, 800, 72},
                           {2560, 1600, 96}, {854, 480, 72}}) {
        EditorView t(EditorDocument(EditorDocument::blank_road(80)));
        t.set_touch(true, sz[2]);
        UiCanvas tc;
        tc.resize(sz[0], sz[1]);
        t.draw(tc, 0.5);
        const std::string at = " (touch " + std::to_string(sz[0]) + "x" + std::to_string(sz[1]) + ")";
        check(inside(t.cell_rect(t.scroll_row(), 0), tc) && inside(t.cell_rect(t.scroll_row(), 6), tc),
              "grid inside canvas" + at);
        check(t.row_pixels() * 3 >= sz[2], "rows a finger can hit" + at);
        for (const auto panel : {EditorView::Panel::Level, EditorView::Panel::Colours}) {
            t.set_panel(panel);
            t.draw(tc, 0.5);
        }
        // Every text field of the map page opens under a finger and draws
        // its banner (name, gravity, fuel, oxygen, rows): taps down the
        // page below its tabs, each one drawn.
        t.set_panel(EditorView::Panel::Level);
        t.draw(tc, 0.5);
        int fields_opened = 0;
        int open_width = 0;
        const float x = float(sz[0] - sz[0] / 8);
        for (int y = 2 * sz[2] + 4; y < sz[1] - sz[2]; y += std::max(4, sz[2] / 6)) {
            t.handle(EditorInput::pointer(K::PointerDown, x, float(y)));
            t.handle(EditorInput::pointer(K::PointerUp, x, float(y)));
            t.draw(tc, 0.5);
            // A field stays open while taps land on it; the next field's
            // banner has another label, so another width.
            const int width = t.text_field_rect().w;
            if (width > 0 && width != open_width) ++fields_opened;
            open_width = width;
        }
        // On the large screens the whole page shows: all five fields.
        const int expected = sz[1] >= 1080 ? 5 : 1;
        check(fields_opened >= expected, "the map page's text fields open by touch" + at + " (" +
                                             std::to_string(fields_opened) + ")");
    }
    {
        const int target = 132;
        EditorView t(EditorDocument(EditorDocument::blank_road(50)));
        t.set_touch(true, target);
        UiCanvas tc;
        tc.resize(2340, 1080);
        t.draw(tc, 0);
        EditorDocument& td = t.document();
        const RoadDocument start = td.road();
        CellBrush brush9;
        brush9.set_slab = true;
        brush9.slab = 9;
        t.set_brush(brush9);
        // A second finger cancels the stroke the first began: no trace, no
        // undo step.
        const UiRect a = t.cell_rect(t.scroll_row() + 2, 0), b = t.cell_rect(t.scroll_row() + 2, 2);
        t.handle(EditorInput::pointer(K::PointerDown, cx(a), cy(a)));
        t.handle(EditorInput::pointer(K::PointerMotion, cx(b), cy(b)));
        t.handle(EditorInput::pointer(K::PointerCancel, cx(b), cy(b)));
        check(td.road() == start && td.undo_depth() == 0, "a cancelled stroke leaves nothing");
        // One finger still draws.
        t.handle(EditorInput::pointer(K::PointerDown, cx(a), cy(a)));
        t.handle(EditorInput::pointer(K::PointerUp, cx(a), cy(a)));
        check(td.undo_depth() == 1 && !(td.road() == start), "a finger draws");
        // The bottom bar's buttons (eight across the width) do what keys do.
        const auto tap_bottom = [&](int i) {
            const float x = 2340.0f * (float(i) + 0.5f) / 8.0f, y = 1080.0f - float(target) / 2.0f;
            t.draw(tc, 0);
            t.handle(EditorInput::pointer(K::PointerDown, x, y));
            t.handle(EditorInput::pointer(K::PointerUp, x, y));
        };
        tap_bottom(0);
        check(t.has_selection() && t.selection().rows == td.rows(), "SELECT ALL");
        tap_bottom(0);
        check(!t.has_selection(), "DESELECT");
        const std::size_t rows = td.rows();
        tap_bottom(4);
        check(td.rows() == rows + 1, "DUPLICATE a row");
        tap_bottom(6);
        check(td.rows() == rows && !t.has_selection(), "DELETE ROWS");
        tap_bottom(1);
        tap_bottom(3);
        check(td.undo_depth() >= 3, "COPY and PASTE");
        // Android's back (Escape) still steps out of a selection first.
        tap_bottom(0);
        t.handle(EditorInput::key_press(Key::Escape));
        check(!t.has_selection(), "back clears the selection");
    }
    {
        // The road's length: longer at once, shorter at once down to the last
        // row with something on it, below that only after asking.
        EditorView r(EditorDocument(EditorDocument::blank_road(40)));  // a deck on every row
        UiCanvas rc;
        rc.resize(1280, 800);
        r.draw(rc, 0);
        EditorDocument& rd = r.document();
        const std::uint16_t deck = rd.cell(35, 3);
        r.request_rows(50);
        check(rd.rows() == 50 && r.rows_question() == 0 && rd.cell(45, 3) == 0, "rows: longer at once, empty");
        r.request_rows(45);
        check(rd.rows() == 45 && r.rows_question() == 0, "rows: empty rows go at once");
        r.request_rows(30);
        check(rd.rows() == 45 && r.rows_question() == 30, "rows: past something it asks");
        r.draw(rc, 0);
        r.handle(EditorInput::key_press(Key::Escape));
        check(rd.rows() == 45 && r.rows_question() == 0, "rows: Esc keeps them");
        r.request_rows(30);
        r.handle(EditorInput::key_press(Key::Enter));
        check(rd.rows() == 30 && rd.cell(35, 3) == 0, "rows: Enter applies, what was there is gone");
        rd.undo();
        check(rd.rows() == 45 && rd.cell(35, 3) == deck && deck != 0, "rows: undo brings them back");
    }
    if (failures) return 1;
    std::cout << "PASS editor-view\n";
    return 0;
}
