// skyroads-editor-snapshot: renders the track editor view of one road to a
// binary PPM, so the UI can be inspected without a window.
//
//   skyroads-editor-snapshot (--ro FILE.RO | --game DIR [--road N] | --new)
//       [--out FILE.ppm] [--size WxH] [--cursor ROW[:LANE]] [--zoom Z]
//       [--select ROW0:LANE0:ROW1:LANE1] [--tool paint|select|fill|pick|erase]
//       [--hover X,Y] [--preview] [--no-grid] [--no-specials] [--no-blocks]
//       [--palette INDEX] [--time SECONDS] [--advanced] [--brush 1..6]
//       [--view3d]  (the 3D view's overlay over black: outlines, brush ghost)
//       [--touch TARGET_PX [--panel brush|level|colours] [--panel-scroll PX] [--field name]]
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iostream>
#include <string>

#include "editor_view.hpp"

namespace {

int usage() {
    std::cerr << "usage: skyroads-editor-snapshot (--ro FILE | --game DIR [--road N] | --new) [--out FILE.ppm]\n"
                 "       [--size WxH] [--cursor ROW[:LANE]] [--zoom Z] [--select R0:L0:R1:L1]\n"
                 "       [--tool NAME] [--hover X,Y] [--preview] [--no-grid] [--no-specials]\n"
                 "       [--no-blocks] [--palette INDEX] [--time SECONDS]\n"
                 "       [--touch TARGET_PX [--panel brush|level|colours] [--panel-scroll PX]\n"
                 "        [--field name]]\n";
    return 2;
}

void write_ppm(const std::string& path, const skyroads::UiCanvas& cv) {
    std::ofstream out(path, std::ios::binary);
    if (!out) throw std::runtime_error("cannot write " + path);
    out << "P6\n" << cv.width() << ' ' << cv.height() << "\n255\n";
    const auto& px = cv.pixels();
    for (std::size_t i = 0; i < px.size(); i += 4) out.write(reinterpret_cast<const char*>(&px[i]), 3);
}

} // namespace

int main(int argc, char** argv) {
    using namespace skyroads;
    std::string ro, game, out = "editor.ppm", select, tool, hover;
    std::size_t road = 1, cursor_row = 0, cursor_lane = 3;
    int width = 1280, height = 800, zoom = -1, palette = -1, touch = 0, panel_scroll = 0;
    std::string panel, field;
    bool advanced = false, view3d = false;
    int brush_structure = 0;
    double time = 0.0;
    bool fresh = false, preview = false, grid = true, specials = true, blocks = true, cursor_set = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) throw std::runtime_error("missing value for " + a);
            return argv[++i];
        };
        try {
            if (a == "--ro") ro = next();
            else if (a == "--game") game = next();
            else if (a == "--road") road = std::stoul(next());
            else if (a == "--new") fresh = true;
            else if (a == "--out") out = next();
            else if (a == "--size") {
                const std::string v = next();
                if (std::sscanf(v.c_str(), "%dx%d", &width, &height) != 2) return usage();
            } else if (a == "--cursor") {
                const std::string v = next();
                unsigned r = 0, l = 4;
                if (std::sscanf(v.c_str(), "%u:%u", &r, &l) < 1) return usage();
                cursor_row = r;
                cursor_lane = l ? l - 1 : 0;
                cursor_set = true;
            } else if (a == "--zoom") zoom = std::stoi(next());
            else if (a == "--select") select = next();
            else if (a == "--tool") tool = next();
            else if (a == "--hover") hover = next();
            else if (a == "--preview") preview = true;
            else if (a == "--no-grid") grid = false;
            else if (a == "--no-specials") specials = false;
            else if (a == "--no-blocks") blocks = false;
            else if (a == "--palette") palette = std::stoi(next());
            else if (a == "--advanced") advanced = true;
            else if (a == "--brush") brush_structure = std::stoi(next());
            else if (a == "--view3d") view3d = true;
            else if (a == "--time") time = std::stod(next());
            else if (a == "--touch") touch = std::stoi(next());
            else if (a == "--panel") panel = next();
            else if (a == "--panel-scroll") panel_scroll = std::stoi(next());
            else if (a == "--field") field = next();
            else return usage();
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
            return usage();
        }
    }
    try {
        EditorDocument doc;
        if (!ro.empty()) doc = EditorDocument::load_ro(ro);
        else if (!game.empty()) doc = EditorDocument::import_from_archive(std::string(game) + "/ROADS.LZS", road);
        else if (!fresh) return usage();

        EditorView view(std::move(doc));
        UiCanvas canvas;
        canvas.resize(width, height);
        if (touch > 0) view.set_touch(true, touch);
        view.layout(width, height);
        if (zoom >= 0) view.set_zoom(zoom);
        view.show_grid = grid;
        view.show_specials = specials;
        view.show_structures = blocks;
        view.set_preview_active(preview);
        if (cursor_set) {
            view.set_cursor({cursor_row, cursor_lane});
            const std::size_t r = cursor_row > 8 ? cursor_row - 8 : 0;
            view.scroll_to_row(r);
            view.set_cursor({cursor_row, cursor_lane});
        }
        if (!select.empty()) {
            unsigned r0, l0, r1, l1;
            if (std::sscanf(select.c_str(), "%u:%u:%u:%u", &r0, &l0, &r1, &l1) != 4) return usage();
            view.set_selection(CellRect::span({r0, l0 ? l0 - 1 : 0}, {r1, l1 ? l1 - 1 : 0}));
        }
        const char* tools[] = {"paint", "select", "fill", "pick", "erase"};
        for (int t = 0; t < 5; ++t) {
            if (tool == tools[t]) view.set_tool(EditorView::Tool(t));
        }
        if (palette >= 0) view.select_palette_entry(std::uint8_t(palette));
        view.set_palette_advanced(advanced);
        if (brush_structure >= 1 && brush_structure <= 6) {
            CellBrush b = view.brush();
            b.set_structure = true;
            b.structure = CellStructure(brush_structure - 1);
            view.set_brush(b);
        }
        if (view3d) {
            view.set_view3d(true);
            view.draw(canvas, time);  // lays out the 3D view, for the hover below
        }
        if (!hover.empty()) {
            float x = 0, y = 0;
            if (std::sscanf(hover.c_str(), "%f,%f", &x, &y) == 2) {
                view.handle(EditorInput::pointer(EditorInput::Kind::PointerMotion, x, y));
            }
        }
        if (touch > 0) {
            if (panel == "level") view.set_panel(EditorView::Panel::Level);
            if (panel == "colours") view.set_panel(EditorView::Panel::Colours);
            view.draw(canvas, time);  // lays the panel out, so it can scroll
            if (panel_scroll > 0) {
                // A finger dragging the panel's page up by that much.
                const float x = float(width) - float(width) / 8.0f, y = float(height) * 0.75f;
                view.handle(EditorInput::pointer(EditorInput::Kind::PointerDown, x, y));
                view.handle(EditorInput::pointer(EditorInput::Kind::PointerMotion, x, y - float(panel_scroll)));
                view.handle(EditorInput::pointer(EditorInput::Kind::PointerUp, x, y - float(panel_scroll)));
            }
            if (field == "name") {
                // A tap on the map's name in the top bar opens it.
                const float x = float(width) * 0.3f, y = float(touch) / 2.0f;
                view.handle(EditorInput::pointer(EditorInput::Kind::PointerDown, x, y));
                view.handle(EditorInput::pointer(EditorInput::Kind::PointerUp, x, y));
            }
        }
        view.draw(canvas, time);
        if (view3d) {
            // The overlay (premultiplied) over the black the shell's road
            // would fill.
            const UiRect r = view.view3d_rect();
            UiCanvas overlay;
            overlay.resize(r.w, r.h);
            view.draw_overlay3d(overlay, time);
            const auto& px = overlay.pixels();
            for (int y = 0; y < r.h; ++y) {
                for (int x = 0; x < r.w; ++x) {
                    const std::size_t at = (std::size_t(y) * std::size_t(r.w) + std::size_t(x)) * 4;
                    if (px[at + 3] == 0) continue;
                    canvas.fill({r.x + x, r.y + y, 1, 1}, Rgba{px[at], px[at + 1], px[at + 2], 255});
                }
            }
        }
        if (preview) {
            const UiRect r = view.preview_rect();
            canvas.vertical_gradient(r, rgb(0x202860), rgb(0x101030));
            canvas.text(r.x + 8, r.y + 8, "(shell 3D preview)", rgb(0xffffff), 1);
        }
        write_ppm(out, canvas);
        std::cout << "wrote " << out << ' ' << width << 'x' << height << " rows=" << view.document().rows()
                  << " issues=" << view.document().validate().size() << '\n';
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
