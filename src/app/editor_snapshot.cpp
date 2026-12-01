// skyroads-editor-snapshot: renders the track editor view of one road to a
// binary PPM, so the UI can be inspected without a window.
//
//   skyroads-editor-snapshot (--ro FILE.RO | --game DIR [--road N] | --new)
//       [--out FILE.ppm] [--size WxH] [--cursor ROW[:LANE]] [--zoom Z]
//       [--select ROW0:LANE0:ROW1:LANE1] [--tool paint|select|fill|pick|erase]
//       [--hover X,Y] [--preview] [--no-grid] [--no-specials] [--no-blocks]
//       [--palette INDEX] [--time SECONDS]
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
                 "       [--no-blocks] [--palette INDEX] [--time SECONDS]\n";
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
    int width = 1280, height = 800, zoom = -1, palette = -1;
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
            else if (a == "--time") time = std::stod(next());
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
        if (!hover.empty()) {
            float x = 0, y = 0;
            if (std::sscanf(hover.c_str(), "%f,%f", &x, &y) == 2) {
                view.handle(EditorInput::pointer(EditorInput::Kind::PointerMotion, x, y));
            }
        }
        view.draw(canvas, time);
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
