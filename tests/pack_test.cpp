// Map packs: the model, saving and loading (also when a save cannot
// finish), and the library binding packs to their base game.
//
//   pack_test GAME_DIR OUT_DIR
//
// Copies GAME_DIR into a temporary library root, makes packs from edited
// roads of its ROADS.LZS (a folder among the user's own packs and a ZIP),
// rescans the library and checks every pack.
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#include "editor_document.hpp"
#include "library.hpp"
#include "pack.hpp"

using namespace skyroads;
namespace fs = std::filesystem;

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

template <typename Action>
void check_nothrow(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << message << " (" << error.what() << ")\n";
        ++failures;
    }
}

void write_text(const fs::path& p, const std::string& text) {
    std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
}

std::string read_text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

const LibraryEntry* by_title(const GameLibrary& lib, const std::string& title) {
    for (const auto& e : lib.entries()) {
        if (e.title == title) return &e;
    }
    return nullptr;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: pack_test GAME_DIR OUT_DIR\n";
        return 2;
    }
    try {
        const fs::path game = argv[1];
        const fs::path out = argv[2];
        if (!fs::exists(game / "ROADS.LZS")) {
            std::cout << "SKIP: no ROADS.LZS in " << game.string() << '\n';
            return 77;
        }
        const fs::path root = out / "pack_library";
        const fs::path mine = out / "pack_user";
        fs::remove_all(root);
        fs::remove_all(mine);
        fs::create_directories(root);
        fs::create_directories(mine);
        fs::copy(game, root / "base", fs::copy_options::recursive);
        const auto base_archive = [&] {
            std::ifstream in(root / "base" / "ROADS.LZS", std::ios::binary);
            return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {});
        }();
        const auto originals = decode_roads_archive(base_archive);

        GameLibrary before({root});
        before.scan();
        check(before.entries().size() == 1, "base game found");
        const LibraryEntry& base = before.entries().at(0);
        const std::string profile = base.report.profile ? base.report.profile->id : "classic-en";

        // ---- the model
        Pack pack = Pack::create("Test Pack");
        pack.details.author = "pack test";
        pack.details.base_edition = profile;
        check(pack.details.id.size() == 16, "new pack has an id");
        check(Pack::create("x").details.id != pack.details.id, "ids differ");
        for (std::size_t i = 1; i <= 4; ++i) {
            EditorDocument d = EditorDocument::from_archive_bytes(base_archive, i);
            d.set_cell(4, 3, 0x0209);
            PackLook look;
            look.world = int(i % 10);
            pack.add_map(d.road(), "Map " + std::to_string(i), look);
        }
        check(pack.maps.size() == 4 && pack.maps[3].id == "M0004" && pack.maps[3].file() == "M0004.RO",
              "map ids");
        pack.maps[2].section = "Harder";
        check(pack.move_map(3, 0) && pack.maps[0].id == "M0004", "move");
        const std::size_t copy = pack.duplicate_map(0);
        check(copy == 1 && pack.maps[1].id == "M0005" && pack.maps[1].name == "Map 4 copy", "duplicate");
        check(pack.remove_map(1) && pack.maps.size() == 4, "remove");
        check(pack.next_map_id() == "M0005", "ids are not reused while higher ones exist");
        pack.files[kPackTitleImage] = {0x89, 'P', 'N', 'G'};
        for (const auto& i : pack.validate()) {
            check(i.severity != RoadIssue::Severity::Error, "no errors: " + i.message);
        }
        PackLook custom;
        custom.image = "SKY.PNG";
        pack.maps[3].look = custom;
        check_throws([&] { (void)pack.package_files(); }, "missing background refused");
        pack.files["SKY.PNG"] = {1, 2, 3};

        // ---- own pictures shared by a map and its copy
        {
            Pack shared = pack;
            const std::size_t copy = shared.duplicate_map(3);
            check(shared.maps[copy].look.image == "SKY.PNG", "a copy shares its original's picture");
            // Back to a world for the copy: the original keeps its picture.
            shared.clear_map_picture(copy);
            check(shared.files.count("SKY.PNG") && shared.maps[3].look.image == "SKY.PNG" &&
                      shared.maps[copy].look.image.empty(),
                  "a shared picture stays while another map uses it");
            check_nothrow([&] { (void)shared.package_files(); }, "the pack still saves");
            // A new picture for one of two sharing maps changes only that map.
            const std::size_t copy2 = shared.duplicate_map(3);
            const std::string original = shared.maps[3].id;
            shared.set_map_picture(3, {9, 9});
            check(shared.maps[3].look.image == original + "BG.PNG" && shared.maps[copy2].look.image == "SKY.PNG" &&
                      shared.files.at("SKY.PNG") == std::vector<std::uint8_t>{1, 2, 3},
                  "a new picture does not change the other map's");
            // The last map using a picture takes it with it.
            shared.remove_map(copy2);
            check(!shared.files.count("SKY.PNG"), "an unused picture leaves the pack");
            shared.clear_map_picture(3);
            check(!shared.files.count(original + "BG.PNG"), "an own picture leaves with its map's");
        }

        // ---- save, reload, save one map, ZIP
        const fs::path folder = unused_pack_folder(mine, pack.details.name);
        check(folder.filename() == "Test Pack", "folder name");
        pack.save(folder);
        check(fs::exists(folder / "PACK.JSON") && fs::exists(folder / "M0004.RO") &&
                  fs::exists(folder / "TITLE.PNG") && fs::exists(folder / "SKY.PNG"),
              "folder written");
        check(unused_pack_folder(mine, "Test Pack").filename() == "Test Pack 2", "next folder name");
        Pack loaded = Pack::load(folder);
        check(loaded.details.id == pack.details.id && loaded.details.name == "Test Pack" &&
                  loaded.details.author == "pack test",
              "details round trip");
        check(loaded.maps.size() == 4, "maps round trip");
        for (std::size_t i = 0; i < 4; ++i) {
            check(loaded.maps[i].id == pack.maps[i].id && loaded.maps[i].name == pack.maps[i].name &&
                      loaded.maps[i].look == pack.maps[i].look && loaded.maps[i].section == pack.maps[i].section,
                  "map " + std::to_string(i));
            check(loaded.maps[i].road.rows == pack.maps[i].road.rows, "road " + std::to_string(i));
        }
        check(loaded.title_image() && loaded.title_image()->size() == 4, "title image");
        check(loaded.manifest_json() == pack.manifest_json(), "stable manifest");

        loaded.maps[1].road.rows.resize(loaded.maps[1].road.rows.size() + 3);
        loaded.save_map(folder, 1);
        check(Pack::load(folder).maps[1].road.rows.size() == loaded.maps[1].road.rows.size(), "save one map");
        // Files in the folder that are not the pack's stay through a save.
        write_text(folder / "NOTES.TXT", "mine");
        write_text(folder / "SKETCH.PNG", "mine");
        write_text(folder / "DRAFT.RO", "mine");

        // A save that cannot finish (here the manifest cannot be replaced)
        // leaves the pack as it was saved before, with every file it names.
        const std::string manifest_before = read_text(folder / "PACK.JSON");
        const std::string removed_file = loaded.maps[2].file();
        loaded.remove_map(2);
        fs::create_directories(folder / "PACK.JSON.tmp");
        check_throws([&] { loaded.save(folder); }, "a save that cannot write the manifest fails");
        check(read_text(folder / "PACK.JSON") == manifest_before && fs::exists(folder / removed_file),
              "the saved pack is untouched by the failed save");
        check_nothrow([&] { check(Pack::load(folder).maps.size() == 4, "and still loads whole"); },
                      "the pack after a failed save");
        fs::remove(folder / "PACK.JSON.tmp");

        loaded.save(folder);
        check(!fs::exists(folder / removed_file), "removed map's file goes");
        check(Pack::load(folder).maps.size() == 3, "three maps left");
        check(read_text(folder / "NOTES.TXT") == "mine" && read_text(folder / "SKETCH.PNG") == "mine" &&
                  read_text(folder / "DRAFT.RO") == "mine",
              "files the pack never named are left alone");
        for (const auto& e : fs::directory_iterator(folder)) {
            check(e.path().extension() != ".tmp", "no temporary files left in the pack");
        }

        // A folder holding a pack of a newer format is never written into.
        {
            const fs::path newer = out / "pack_newer";
            fs::remove_all(newer);
            fs::create_directories(newer);
            const std::string manifest = "{\"format\":\"skyroads-pack/9\",\"id\":\"x\",\"name\":\"Later\",\"maps\":[]}";
            write_text(newer / "PACK.JSON", manifest);
            check_throws([&] { loaded.save(newer); }, "a newer pack's folder is refused");
            check(read_text(newer / "PACK.JSON") == manifest && !fs::exists(newer / "M0001.RO"),
                  "and nothing in it is touched");
        }

        const fs::path zip = root / "shared-pack.zip";
        Pack shared = Pack::load(folder);
        shared.details.name = "Shared Pack";
        shared.details.id = new_pack_id();
        shared.export_zip(zip);
        check(Pack::load(zip).maps.size() == 3 && Pack::load(zip).details.name == "Shared Pack", "zip round trip");
        shared.details.name = "Shared Pack";
        shared.export_zip(zip);
        check(Pack::load(zip).details.name == "Shared Pack" && !fs::exists(root / "shared-pack.zip.tmp"),
              "an exported ZIP is replaced in one step");
        check_throws([&] { pack.save(root / "base"); }, "game distribution refused");

        // ---- the library
        GameLibrary lib({root});
        lib.set_user_packs_root(mine);
        lib.scan();
        std::size_t packs = 0;
        for (const auto& e : lib.entries()) {
            if (!e.pack) continue;
            ++packs;
            check(e.pack_data != nullptr, "pack data: " + e.title);
            check(e.base_entry_id == base.id, "bound to base: " + e.title);
            check(e.report.playable() && e.provider != nullptr, "playable: " + e.title);
        }
        check(packs == 2, "two packs: yours and the shared ZIP");
        const LibraryEntry* own = by_title(lib, "Test Pack");
        check(own && own->own_pack() && own->pack_folder == folder, "your pack is editable");
        check(own && own->id == pack.details.id, "pack keyed by its id");
        const LibraryEntry* shared_entry = by_title(lib, "Shared Pack");
        check(shared_entry && !shared_entry->own_pack(), "shared pack is read-only");
        check(lib.entries().front().title == base.title, "games before packs");
        check(own && lib.find(own->id) == own, "find by id");

        // Every release is the same game: a pack made with an edition that is
        // not in the library plays with the one that is, and says so.
        Pack orphan = Pack::create("Orphan");
        orphan.details.base_edition = profile == "classic-fr" ? "xmas-en" : "classic-fr";
        orphan.add_map(originals[1], "One", {});
        orphan.save(unused_pack_folder(mine, "Orphan"));
        lib.scan();
        const LibraryEntry* orphan_entry = by_title(lib, "Orphan");
        check(orphan_entry && orphan_entry->report.playable() && orphan_entry->base_entry_id == base.id &&
                  orphan_entry->base_note.find("same game") != std::string::npos,
              "a pack of another edition plays with the installed one");
        own = by_title(lib, "Test Pack");
        check(own && own->base_note.empty(), "a pack of the installed edition needs no note");
        {
            // Without any game it cannot be played.
            GameLibrary bare({out / "pack_no_games"});
            fs::create_directories(out / "pack_no_games");
            bare.set_user_packs_root(mine);
            bare.scan();
            const LibraryEntry* alone = by_title(bare, "Orphan");
            check(alone && !alone->report.playable() && !alone->report.notes.empty(), "no game at all reported");
        }

        // The same picture in other editions' world slots.
        check(world_picture("classic-en", 4) == "E4" && world_picture("classic-fr", 3) == "E4" &&
                  world_picture("xmas-de", 2) == "E4" && world_picture("xmas-en", 0) == world_picture("classic-fr", 0) &&
                  world_picture("beta-cosmonaut2", 4) == "E4" && world_picture("beta-cosmonaut2", 1) == "B1" &&
                  world_picture("compatible", 1).empty() && world_picture("classic-en", 10).empty(),
              "world pictures by edition");

        // The rescan rebuilt the entry list: look the pack up again.
        own = by_title(lib, "Test Pack");
        UserDataStore store(out / "pack_userdata");
        if (own) check(store.installation_dir(*own).parent_path().filename() == "pack-data", "pack data folder");

        if (failures) return 1;
        std::cout << "PASS pack packs=" << packs << " maps=" << pack.maps.size() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
