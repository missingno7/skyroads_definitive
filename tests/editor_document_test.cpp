// Track editor model tests.
//
//   editor_document_test unit OUT_DIR        cell semantics + document ops
//   editor_document_test archive ROADS.LZS    every road: edits, undo all,
//                                             redo all, engine consistency
//   editor_document_test ro DIR OUT_DIR       .RO byte round trip (77 if DIR absent)
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "editor_document.hpp"
#include "file_io.hpp"
#include "gameplay_scene.hpp"
#include "road_cell_semantics.hpp"

using namespace skyroads;

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

template <typename Action>
void check_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    std::cerr << "FAIL: " << message << " (no exception)\n";
    ++failures;
}

bool same_palette(const LevelPalette& a, const LevelPalette& b) { return palette_equal(a, b); }

bool vga_is(const VgaColor& c, int r, int g, int b) { return c.red == r && c.green == g && c.blue == b; }

RoadDocument numbered_road(std::size_t rows) {
    RoadDocument r = EditorDocument::blank_road(rows);
    for (std::size_t i = 0; i < rows; ++i) {
        for (std::size_t l = 0; l < kRoadLanes; ++l) r.rows[i][l] = std::uint16_t(((i * 7 + l) % 15) + 1);
    }
    return r;
}

// ------------------------------------------------------------- semantics

void test_semantics() {
    for (std::uint32_t w = 0; w <= 0xFFFFu; ++w) {
        if (encode_cell(decode_cell(std::uint16_t(w))) != w) {
            check(false, "decode/encode loses word " + std::to_string(w));
            break;
        }
    }
    const RoadCellFields f = decode_cell(0x0375);
    check(f.slab == 5 && f.roof == 7 && f.structure == 3 && f.structure_type() == CellStructure::Arch,
          "decode fields");
    check(cell_word_valid(0x0575) && !cell_word_valid(0x0600) && !cell_word_valid(0x1001), "valid words");
    check(normalized_cell(0x0175) == 0x0105 && normalized_cell(0x0675) == 0x0075 && normalized_cell(0x0275) == 0x0275,
          "norm_road");

    // editor.c key semantics.
    check(editor_set_slab(0x0234, 5) == 0x0235, "slab key keeps structure and roof");
    check(editor_set_slab(0x0034, 5) == 0x0005, "no structure clears roof");
    check(editor_set_structure(0x0005, CellStructure::Wall) == 0x0205, "structure key");
    check(editor_set_roof(0x0205, 7) == 0x0275, "roof key");
    check(editor_set_roof(0x0005, 7) == 0x0005, "roof without structure is dropped");
    check(editor_clear_roof(0x0275) == 0x0205, "shift+space");
    check(editor_set_structure(0x0275, CellStructure::Slab) == 0x0005, "slab structure clears roof");
    check(editor_set_slab(0x1235, 1) == 0x0231, "slab key masks to 0xFF0");

    check(surface_effect(2) == SurfaceEffect::Sticky && surface_effect(8) == SurfaceEffect::Slippery &&
              surface_effect(9) == SurfaceEffect::Supplies && surface_effect(10) == SurfaceEffect::SpeedUp &&
              surface_effect(12) == SurfaceEffect::Burning && surface_effect(1) == SurfaceEffect::Normal,
          "surface effects");
    check(top_effect(0x0290) == SurfaceEffect::Supplies && deck_effect(0x020C) == SurfaceEffect::Burning, "top/deck");
    check(kSlipperySlab == kSlipperyColour && kBrakeSlab == kStickyColour && kSuppliesSlab == kSuppliesColour &&
              kSpeedSlab == kSpeedUpColour && kFireSlab == kBurningColour,
          "effects match process_slab");
    for (std::uint8_t t = 0; t < 6; ++t) {
        const uint16_t expect = gameplay_detail::roof_for_type(t);
        const int h = structure_height(CellStructure(t));
        check(expect == (h == 0 ? kGameplayGround : h == 1 ? kGameplayRoof : kGameplayDoubleRoof),
              "structure height matches roof_for_type");
    }

    check(slab_colour_for_key('q') == 9 && slab_colour_for_key('w') == 10 && slab_colour_for_key('e') == 2 &&
              slab_colour_for_key('r') == 8 && slab_colour_for_key('t') == 12 && slab_colour_for_key(' ') == 0 &&
              slab_colour_for_key(';') == 15 && slab_colour_for_key('a') == 1 && slab_colour_for_key('z') == -1,
          "pcolorkeys");
    check(roof_colour_for_key('Q') == 9 && roof_colour_for_key(':') == 15 && roof_colour_for_key('A') == 1, "rcolorkeys");
    for (std::uint8_t c = 0; c < 16; ++c) {
        check(slab_colour_for_key(slab_colour_key(c)) == c, "slab key inverse");
        if (c) check(roof_colour_for_key(roof_colour_key(c)) == c, "roof key inverse");
    }
    check(structure_catalog().size() == 6 && structure_catalog()[5].key == '6' &&
              std::string(structure_catalog()[4].name) == "2*wall",
          "structure catalog");
    check(special_surface_catalog()[0].colour == 9 && special_surface_catalog()[0].key == 'q', "surface catalog");

    const CellPaletteRoles tunnel = cell_palette_roles(0x0105);
    check(tunnel.deck == 5 && tunnel.deck_front == 20 && tunnel.deck_side == 35 && tunnel.top == 68 &&
              tunnel.inside == 67,
          "tunnel roles");
    const CellPaletteRoles arch = cell_palette_roles(0x0305);
    check(arch.top == 61 && arch.inside == 65 && arch.front == 62, "arch roles");
    check(cell_palette_roles(0x0375).top == 7 && cell_palette_roles(0x0070).top == kNoPaletteEntry, "roof roles");
    check(cell_palette_roles(0).deck == kNoPaletteEntry, "empty roles");
    check(editable_palette_entry(0x0105) == 68 && editable_palette_entry(0x0405) == 61 &&
              editable_palette_entry(0x0009) == kNoPaletteEntry && editable_palette_entry(0x0005) == 5,
          "editable entry (editor.c col)");

    // ray_trace() against a palette from a shipped .RO (jaan_1.ro).
    LevelPalette p{};
    p[1] = {2, 52, 41};
    p[61] = {61, 37, 35};
    p[68] = {61, 37, 35};
    ray_trace_palette(p);
    check(vga_is(p[16], 1, 43, 34) && vga_is(p[31], 1, 37, 29) && vga_is(p[46], 1, 31, 24), "slab shades");
    check(vga_is(p[62], 50, 30, 29) && vga_is(p[63], 43, 26, 25) && vga_is(p[64], 36, 22, 21) &&
              vga_is(p[65], 36, 22, 21),
          "wall shades");
    check(vga_is(p[66], 50, 30, 29) && vga_is(p[67], 36, 22, 21) && vga_is(p[69], 58, 35, 33) &&
              vga_is(p[70], 50, 30, 28) && vga_is(p[71], 36, 22, 21),
          "tunnel shades");
    check(!derive_shades_from(p, 16) && derive_shades_from(p, 61) && is_base_palette_entry(68), "base entries");
    check(palette_entry_role(24).find("front") != std::string::npos, "palette role");
    check(describe_cell(0x0290).find("supplies") != std::string::npos, "describe");

    CellBrush b;
    b.set_structure = true;
    b.structure = CellStructure::DoubleWall;
    b.set_roof = true;
    b.roof = 9;
    check(b.apply(0x0003) == 0x0493, "brush structure+roof");
    CellBrush deck;
    deck.set_slab = true;
    deck.slab = 4;
    check(deck.apply(0x0493) == 0x0494 && deck.apply(0) == 4, "brush deck only");
    CellBrush erase;
    erase.erase = true;
    check(erase.apply(0x0493) == 0, "erase brush");
    check(CellBrush::word(0x0493).apply(0) == 0x0493, "word brush");
}

// -------------------------------------------------------------- document

void test_rows_and_clipboard() {
    const RoadDocument base = numbered_road(10);
    EditorDocument d(base);
    check(!d.dirty() && !d.can_undo(), "fresh document is clean");

    // Insert (editor.c Ins with memmove semantics).
    check(d.insert_rows(2), "insert");
    check(d.rows() == 11 && d.road().rows[2] == RoadRow{} && d.road().rows[3] == base.rows[2] &&
              d.road().rows[10] == base.rows[9] && d.road().rows[1] == base.rows[1],
          "insert shifts rows forward");
    check(d.dirty(), "insert dirties");
    check(d.undo() && d.road() == base && !d.dirty(), "undo insert");
    check(d.redo() && d.rows() == 11 && d.dirty(), "redo insert");
    check(d.undo(), "undo again");

    check(d.delete_rows(0, 3) && d.rows() == 7 && d.road().rows[0] == base.rows[3], "delete");
    check(d.undo() && d.road() == base, "undo delete");
    check(!d.delete_rows(10) && !d.insert_rows(11), "row ops out of range");

    // Copy / paste beyond the end grows the road and clips lanes.
    const CellBlock block = d.copy({0, 2, 2, 3});
    check(block.rows == 2 && block.lanes == 3 && block.at(1, 0) == base.rows[1][2], "copy");
    check(d.paste(9, 5, block), "paste");
    check(d.rows() == 11 && d.cell(9, 5) == base.rows[0][2] && d.cell(10, 6) == base.rows[1][3] &&
              d.cell(10, 0) == 0,
          "paste grows and clips");
    check(d.undo_depth() == 1, "paste is one step");
    check(d.undo() && d.road() == base, "undo paste");

    // Transparent paste.
    CellBlock sparse{1, 2, {0, 0x0205}};
    check(d.paste(4, 0, sparse, true) && d.cell(4, 0) == base.rows[4][0] && d.cell(4, 1) == 0x0205, "skip empty");
    check(d.undo() && d.road() == base, "undo sparse paste");

    // Cut, then paste the clipboard.
    d.cut({3, 0, 2, kRoadLanes});
    check(d.cell(3, 4) == 0 && d.cell(4, 6) == 0 && d.clipboard().rows == 2, "cut clears");
    check(d.paste_clipboard(6, 0) && d.road().rows[6] == base.rows[3] && d.road().rows[7] == base.rows[4],
          "paste clipboard");
    check(d.undo() && d.undo() && d.road() == base, "undo cut+paste");

    // Duplicate rows.
    check(d.duplicate_rows(2, 3) && d.rows() == 13 && d.road().rows[5] == base.rows[2] &&
              d.road().rows[7] == base.rows[4] && d.road().rows[8] == base.rows[5],
          "duplicate rows");
    check(d.undo() && d.road() == base, "undo duplicate");

    // Fill with a brush is one step.
    CellBrush wall;
    wall.set_structure = true;
    wall.structure = CellStructure::Wall;
    check(d.fill({1, 1, 3, 2}, wall) == 6 && d.undo_depth() == 1, "fill one step");
    check(decode_cell(d.cell(2, 2)).structure == 2 && decode_cell(d.cell(2, 2)).slab == base.rows[2][2],
          "fill keeps deck");
    check(d.undo() && d.road() == base, "undo fill");

    // Drag paint coalescing: many paints, one step; repeats keep first before.
    d.begin_group("paint");
    for (std::size_t r = 0; r < 5; ++r) d.set_cell(r, 3, 0x0009);
    d.set_cell(2, 3, 0x000C);
    d.set_cell(2, 3, 0x0009);
    d.end_group();
    check(d.undo_depth() == 1 && d.cell(2, 3) == 9, "stroke coalesces");
    check(d.undo() && d.road() == base, "undo stroke");
    d.begin_group("noop");
    d.set_cell(0, 0, 0x0777 & 0x0FFF);
    d.set_cell(0, 0, base.rows[0][0]);
    d.end_group();
    check(d.undo_depth() == 0 && d.can_redo(), "no-op stroke is dropped");

    // Trailing empty rows.
    d.insert_rows(d.rows(), 3);
    check(d.stage_length() == 10 && d.trim_trailing_empty_rows() && d.rows() == 10, "trim");
    d.undo();
    d.undo();
    check(d.road() == base, "undo trim");
}

void test_history_and_settings() {
    EditorDocument d(numbered_road(6));
    const RoadDocument base = d.road();
    d.set_gravity(9);
    d.set_gravity(10);
    d.set_gravity(11);
    check(d.undo_depth() == 1 && d.road().config.gravity == 11, "gravity nudges coalesce");
    d.set_fuel_distance(321);
    check(d.undo_depth() == 2, "other field is a new step");
    d.undo();
    d.undo();
    check(d.road() == base && !d.dirty(), "undo settings");

    VgaColor c{10, 20, 30};
    d.set_palette_entry(3, c, true);
    d.set_palette_entry(3, {11, 20, 30}, true);
    check(d.undo_depth() == 1, "palette edits of one entry coalesce");
    check(vga_is(d.road().palette[3], 11, 20, 30) && vga_is(d.road().palette[18], 9, 16, 24), "shades derived");
    d.set_palette_entry(4, {1, 2, 3}, false);
    check(d.undo_depth() == 2 && vga_is(d.road().palette[19], base.palette[19].red, base.palette[19].green,
                                         base.palette[19].blue),
          "no derive when disabled");
    d.undo();
    d.undo();
    check(same_palette(d.road().palette, base.palette), "undo palette");
    d.rederive_all_shades();
    d.undo();
    check(d.road() == base, "undo rederive");

    // Dirty tracking around a save point.
    d.set_cell(0, 0, 0);
    d.mark_clean();
    check(!d.dirty(), "clean after save");
    d.set_gravity(4);
    check(d.dirty(), "dirty after edit");
    d.undo();
    check(!d.dirty(), "clean again after undo to the save point");
    d.undo();
    check(d.dirty(), "dirty before the save point");
    d.redo();
    check(!d.dirty(), "redo back to the save point");
    d.set_gravity(5);
    d.set_gravity(6);  // must not merge into the saved step
    d.undo();
    check(!d.dirty(), "coalescing never crosses the save point");

    // Bounded history.
    EditorDocument h(numbered_road(3));
    h.set_history_limit(5);
    for (int i = 0; i < 10; ++i) h.set_cell(0, 0, std::uint16_t(i + 1));
    check(h.undo_depth() == 5, "history bounded");
    int undone = 0;
    while (h.undo()) ++undone;
    check(undone == 5 && h.cell(0, 0) == 5, "bounded undo stops at the limit");
    check(h.dirty(), "trimmed history stays dirty");
    h.set_name("renamed");
    check(h.road().name == "renamed" && h.undo() && h.road().name != "renamed", "rename undo");
}

void test_validation() {
    using S = RoadIssue::Severity;
    auto has = [](const std::vector<RoadIssue>& v, S sev, const std::string& needle) {
        for (const auto& i : v) {
            if (i.severity == sev && i.message.find(needle) != std::string::npos) return true;
        }
        return false;
    };
    EditorDocument ok;
    std::size_t packed = 0;
    const auto clean = ok.validate(&packed);
    check(clean.empty(), "blank road validates cleanly");
    check(packed > kRoadsLevelHeaderBytes && packed == ok.packed_size(), "packed size");

    RoadDocument r = EditorDocument::blank_road(501);
    r.config.gravity = 30;
    r.rows[10][0] = 0x0175;  // tunnel with a top colour
    r.rows[3][3] = 0;
    r.rows[500] = RoadRow{};
    EditorDocument w(r);
    const auto issues = w.validate();
    check(has(issues, S::Warning, "500 rows"), "500-row warning");
    check(has(issues, S::Warning, "gravity 30"), "gravity range warning");
    check(has(issues, S::Warning, "tunnel"), "tunnel roof warning");
    check(has(issues, S::Warning, "trailing empty"), "trailing rows warning");
    check(has(issues, S::Warning, "start position"), "start deck warning");

    RoadDocument bad = EditorDocument::blank_road(5);
    bad.rows[1][1] = 0x0700;
    check(has(EditorDocument(bad).validate(), S::Error, "invalid road word"), "invalid word error");

    // A road that cannot fit in a 64 KiB archive.
    RoadDocument huge = EditorDocument::blank_road(kMaxEditorRows);
    std::mt19937 rng(7);
    for (auto& row : huge.rows) {
        for (auto& c : row) c = std::uint16_t((rng() % 6) << 8 | (rng() % 16) << 4 | (rng() % 16));
    }
    EditorDocument hd(huge);
    check(has(hd.validate(), S::Error, "64 KiB"), "archive size error");
    std::vector<RoadDocument> small{EditorDocument::blank_road(4), EditorDocument::blank_road(4)};
    const auto archive = build_roads_archive(small);
    check_throws([&] { (void)hd.archive_with(archive, 1); }, "oversized archive throws");
    check(!hd.insert_rows(0) && !hd.paste(kMaxEditorRows, 0, CellBlock{1, 1, {1}}), "row limit");
}

void test_files(const std::filesystem::path& out) {
    std::filesystem::create_directories(out);
    EditorDocument d(numbered_road(12));
    d.set_cell(5, 5, 0x0493);
    const auto path = out / "test_road.ro";
    d.save_ro(path);
    check(!d.dirty() && d.save_path() == path, "save marks clean");
    EditorDocument back = EditorDocument::load_ro(path);
    check(back.road() == d.road() && back.save_path() == path && back.road().name == "test_road", "load .RO");
    check(read_file(path) == write_ro(d.road()), "saved bytes");

    // Archive import/export by index.
    std::vector<RoadDocument> roads{EditorDocument::blank_road(8), numbered_road(9), EditorDocument::blank_road(7)};
    const auto archive_path = out / "base" / "ROADS.LZS";
    write_file_atomic(archive_path, build_roads_archive(roads));
    EditorDocument imported = EditorDocument::import_from_archive(archive_path, 1);
    check(imported.road() == roads[1] && imported.save_path().empty(), "import by index");
    check(imported.is_protected(archive_path) && imported.is_protected(out / "base" / "OTHER.RO"),
          "archive source protected");
    check_throws([&] { imported.save(); }, "save without path throws");
    check_throws([&] { imported.save_ro(out / "base" / "ROAD1.RO"); }, "save into the source dir refused");
    check_throws([&] { imported.export_to_archive(archive_path, 1, archive_path); }, "overwrite archive refused");
    imported.set_cell(0, 0, 0x0175);  // normalized on export
    const auto exported = out / "export" / "ROADS.LZS";
    imported.export_to_archive(archive_path, 1, exported);
    const auto decoded = decode_roads_archive(read_file(exported));
    RoadDocument expect = imported.road();
    normalize_road_cells(expect);
    check(decoded.size() == 3 && decoded[1] == expect && decoded[0] == roads[0] && decoded[2] == roads[2],
          "export replaces one road");
    check(decoded[1].rows[0][0] == 0x0105, "export normalizes tunnel roof");
    const auto appended = imported.archive_with(read_file(archive_path), 3);
    check(decode_roads_archive(appended).size() == 4, "archive append");
    check_throws([&] { (void)imported.archive_with(read_file(archive_path), 5); }, "index past end");
    check_throws([&] { (void)EditorDocument::import_from_archive(archive_path, 3); }, "import past end");

    // Distribution detection.
    const auto dist = out / "dist";
    std::filesystem::create_directories(dist);
    write_file_atomic(dist / "TREKDAT.LZS", {1, 2, 3});
    EditorDocument any;
    check(any.is_protected(dist / "MY.RO"), "distribution dirs protected");
    check_throws([&] { any.save_ro(dist / "MY.RO"); }, "save into distribution refused");
    const auto camp = out / "camp";
    std::filesystem::create_directories(camp);
    write_file_atomic(camp / "ROADS.LZS", {1});
    write_file_atomic(camp / "PACK.JSON", std::vector<std::uint8_t>{'{', '}'});
    check(!any.is_protected(camp / "M0001.RO"), "pack folders writable");
    any.protect_path(out / "locked");
    check(any.is_protected(out / "locked" / "x.ro") && !any.is_protected(out / "unlocked.ro"), "explicit protect");
}

int run_unit(const std::filesystem::path& out) {
    test_semantics();
    test_rows_and_clipboard();
    test_history_and_settings();
    test_validation();
    test_files(out);
    if (failures) return 1;
    std::cout << "PASS editor-document unit words=65536\n";
    return 0;
}

// -------------------------------------------------------- archive corpus

// A deterministic mixed edit session; returns the number of edits made.
int edit_session(EditorDocument& d, std::mt19937& rng) {
    int edits = 0;
    auto rnd = [&](std::size_t n) { return n ? std::size_t(rng() % n) : 0; };
    for (int k = 0; k < 40; ++k) {
        const std::size_t rows = d.rows();
        switch (rng() % 12) {
        case 0: d.set_cell(rnd(rows), rnd(7), std::uint16_t(rng() & 0x05FF)); break;
        case 1: {
            CellBrush b;
            b.set_structure = rng() % 2;
            b.structure = CellStructure(rnd(6));
            b.set_slab = rng() % 2;
            b.slab = std::uint8_t(rnd(16));
            b.set_roof = rng() % 2;
            b.roof = std::uint8_t(rnd(16));
            d.begin_group("stroke");
            for (int i = 0; i < 6; ++i) d.paint(rnd(rows), rnd(7), b);
            d.end_group();
            break;
        }
        case 2: d.fill({rnd(rows), rnd(7), 1 + rnd(5), 1 + rnd(4)}, CellBrush::word(std::uint16_t(rng() & 0x05FF))); break;
        case 3: d.insert_rows(rnd(rows + 1), 1 + rnd(3)); break;
        case 4:
            if (rows > 4) d.delete_rows(rnd(rows), 1 + rnd(3));
            break;
        case 5: d.copy_to_clipboard({rnd(rows), rnd(7), 1 + rnd(6), 1 + rnd(7)}); d.paste_clipboard(rnd(rows + 4), rnd(7), rng() % 2); break;
        case 6: d.duplicate_rows(rnd(rows), 1 + rnd(4)); break;
        case 7: d.set_palette_entry(std::uint8_t(rnd(72)), {std::uint8_t(rnd(64)), std::uint8_t(rnd(64)), std::uint8_t(rnd(64))}, rng() % 2); break;
        case 8: d.set_gravity(std::uint16_t(4 + rnd(17))); break;
        case 9: d.cut({rnd(rows), rnd(7), 1 + rnd(3), 1 + rnd(3)}); break;
        case 10: d.set_oxygen_time(std::uint16_t(1 + rnd(800))); break;
        case 11: d.rederive_all_shades(); break;
        }
        ++edits;
    }
    return edits;
}

int run_archive(const std::string& path) {
    const auto bytes = read_file(path);
    // Demo archives keep 31 directory entries but omit roads (present()).
    const RoadsArchive archive = RoadsArchive::parse(bytes);
    std::vector<RoadDocument> roads(archive.level_count());
    std::vector<bool> present(archive.level_count());
    bool complete = true;
    for (std::size_t i = 0; i < archive.level_count(); ++i) {
        present[i] = archive.present(i);
        complete = complete && present[i];
        if (present[i]) roads[i] = road_from_decoded(archive.decode(i));
    }
    check(!roads.empty(), "archive has roads");
    std::size_t cells = 0, role_checks = 0;
    std::mt19937 rng(1993);
    for (std::size_t i = 0; i < roads.size(); ++i) {
        if (!present[i]) continue;
        const RoadDocument& original = roads[i];
        // Lossless semantic decode of every word.
        for (const auto& row : original.rows) {
            for (const auto w : row) {
                ++cells;
                if (encode_cell(decode_cell(w)) != w) check(false, "semantic round trip of road " + std::to_string(i));
                check(cell_word_valid(w) && normalized_cell(w) == w, "shipped words are normalized");
            }
        }
        // Palette roles agree with the engine's scene material identities.
        if (i >= 1 && i <= kPlayableLevelCount) {
            DecodedRoadLevel level;
            level.archive_index = i;
            level.config = original.config;
            level.palette = original.palette;
            level.rows = original.rows;
            const auto geometry = DecodedLevelGeometry::decode(level, i - 1);
            for (const auto& g : geometry->cells()) {
                const CellPaletteRoles r = cell_palette_roles(g.raw);
                const std::uint8_t none = kNoPaletteEntry;
                check((r.deck == none ? 0 : r.deck) == g.material.deck, "deck role");
                check((r.deck_side == none ? 0 : r.deck_side) == g.material.exposed_side, "side role");
                check((r.deck_front == none ? 0 : r.deck_front) == g.material.exposed_front, "front role");
                const CellStructure st = decode_cell(g.raw).structure_type();
                if (st != CellStructure::Slab && st != CellStructure::Tunnel) {
                    check(r.top == g.material.raised_roof, "raised roof role");
                }
                if (st == CellStructure::Tunnel || structure_is_open(st)) {
                    check(r.inside == g.material.interior, "interior role");
                }
                ++role_checks;
            }
        }
        // Edit, undo everything, compare; redo everything, compare.
        EditorDocument d = EditorDocument::from_archive_bytes(bytes, i, path);
        check(d.road() == original && !d.dirty(), "import road " + std::to_string(i));
        d.set_history_limit(100000);
        edit_session(d, rng);
        const RoadDocument edited = d.road();
        std::size_t undone = 0;
        while (d.undo()) ++undone;
        check(d.road() == original, "undo all restores road " + std::to_string(i));
        check(!d.dirty(), "undo all is clean for road " + std::to_string(i));
        while (d.redo()) {
        }
        check(d.road() == edited, "redo all reproduces road " + std::to_string(i));
        while (d.undo()) {
        }
        check(d.road() == original, "second undo all, road " + std::to_string(i));
        // Re-pack the untouched road into the archive.
        if (complete) {
            const auto rebuilt = decode_roads_archive(d.archive_with(bytes, i));
            check(rebuilt.size() == roads.size() && rebuilt[i] == original, "repack road " + std::to_string(i));
        }
        check(undone > 0, "edits were recorded for road " + std::to_string(i));
    }
    if (failures) return 1;
    std::cout << "PASS editor-document archive roads=" << roads.size() << " cells=" << cells
              << " role_checks=" << role_checks << "\n";
    return 0;
}

// --------------------------------------------------------- .RO round trip

int run_ro(const std::filesystem::path& dir, const std::filesystem::path& out) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        std::cout << "SKIP: no historical .RO directory at " << dir.string() << '\n';
        return 77;
    }
    std::filesystem::create_directories(out, ec);
    std::size_t files = 0, rows = 0;
    std::vector<std::filesystem::path> paths;
    for (const auto& e : std::filesystem::directory_iterator(dir)) {
        std::string ext = e.path().extension().string();
        for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (e.is_regular_file() && ext == ".ro") paths.push_back(e.path());
    }
    if (paths.empty()) {
        std::cout << "SKIP: no .RO files in " << dir.string() << '\n';
        return 77;
    }
    std::sort(paths.begin(), paths.end());
    for (const auto& p : paths) {
        const auto bytes = read_file(p);
        EditorDocument d = EditorDocument::load_ro(p);
        check(write_ro(d.road()) == bytes, "byte round trip " + p.filename().string());
        // The historical directory ships CONVROAD.EXE: it is protected.
        check(d.save_path().empty() && d.is_protected(p), "historical file protected " + p.filename().string());
        check_throws([&] { d.save_ro(p); }, "refuse overwriting " + p.filename().string());
        // Edits and undo keep the bytes.
        d.insert_rows(0, 2);
        d.set_cell(0, 3, 0x0209);
        d.set_gravity(12);
        while (d.undo()) {
        }
        check(write_ro(d.road()) == bytes, "undo keeps bytes " + p.filename().string());
        const auto copy = out / p.filename();
        d.save_ro(copy);
        check(read_file(copy) == bytes, "save copy " + p.filename().string());
        rows += d.rows();
        ++files;
    }
    if (failures) return 1;
    std::cout << "PASS editor-document ro files=" << files << " rows=" << rows << "\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const std::string mode = argc > 1 ? argv[1] : "unit";
        if (mode == "unit") return run_unit(argc > 2 ? argv[2] : "editor_document_out");
        if (mode == "archive" && argc > 2) return run_archive(argv[2]);
        if (mode == "ro" && argc > 3) return run_ro(argv[2], argv[3]);
        std::cerr << "usage: editor_document_test unit OUT | archive ROADS.LZS | ro DIR OUT\n";
        return 2;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: exception: " << e.what() << '\n';
        return 1;
    }
}
