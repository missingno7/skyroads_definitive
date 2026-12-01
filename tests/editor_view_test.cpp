// Editor view interaction tests (no SDL, no game data).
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
    check(v.handle(EditorInput::character('s', true, true)).kind == EditorCommand::Kind::SaveAs, "ctrl+shift+s");
    check(v.handle(EditorInput::key_press(Key::F10)).kind == EditorCommand::Kind::Save, "F10 save");
    check(v.handle(EditorInput::character('e', false, true)).kind == EditorCommand::Kind::ExportRoads, "ctrl+e");
    check(v.handle(EditorInput::character('p', false, true)).kind == EditorCommand::Kind::PublishCampaign, "ctrl+p");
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
    if (failures) return 1;
    std::cout << "PASS editor-view\n";
    return 0;
}
