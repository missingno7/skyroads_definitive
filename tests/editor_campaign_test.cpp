// Campaign packages written by the editor are recognized by GameLibrary.
//
//   editor_campaign_test GAME_DIR OUT_DIR
//
// Copies GAME_DIR into a temporary library root, builds a campaign from
// three edited roads of its ROADS.LZS, publishes it as a directory and as
// a ZIP, rescans the library and checks the mounted campaigns, then loads
// both packages back.
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

#include "campaign_builder.hpp"
#include "editor_document.hpp"
#include "library.hpp"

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

bool has_warning(const std::vector<RoadIssue>& v, const std::string& needle) {
    for (const auto& i : v) {
        if (i.message.find(needle) != std::string::npos) return true;
    }
    return false;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: editor_campaign_test GAME_DIR OUT_DIR\n";
        return 2;
    }
    try {
        namespace fs = std::filesystem;
        const fs::path game = argv[1];
        const fs::path out = argv[2];
        if (!fs::exists(game / "ROADS.LZS")) {
            std::cout << "SKIP: no ROADS.LZS in " << game.string() << '\n';
            return 77;
        }
        const fs::path root = out / "library";
        fs::remove_all(root);
        fs::create_directories(root);
        fs::copy(game, root / "base", fs::copy_options::recursive);

        GameLibrary before({root});
        before.scan();
        check(before.entries().size() == 1, "base distribution found");
        const LibraryEntry& base = before.entries().at(0);
        check(base.report.playable() && base.report.profile != nullptr, "base playable");
        const std::string base_id = base.id;
        const std::string profile = base.report.profile ? base.report.profile->id : "classic-en";

        const auto base_archive = read_file_bytes(root / "base" / "ROADS.LZS");
        const auto originals = decode_roads_archive(base_archive);

        CampaignProject project;
        project.manifest.name = "Editor Test Campaign";
        project.manifest.author = "editor test";
        project.manifest.description = "three edited roads";
        project.manifest.version = "1.2";
        project.manifest.base_edition = profile;
        std::vector<RoadDocument> edited;
        for (std::size_t i = 1; i <= 3; ++i) {
            EditorDocument d = EditorDocument::import_from_archive(root / "base" / "ROADS.LZS", i);
            d.set_cell(4, 3, 0x0209);  // a wall with a supplies deck
            d.set_gravity(std::uint16_t(5 + i));
            d.insert_rows(10, 2);
            project.add_road(d.road());
            edited.push_back(d.road());
            // The distribution is never a valid target.
            check_throws([&] { d.save_ro(root / "base" / "ROAD.RO"); }, "save into base refused");
        }
        check(project.roads.size() == 3 && project.roads[2].file_name == "ROAD03.RO", "road file names");
        const auto issues = project.validate();
        check(has_warning(issues, "3 roads"), "fewer-than-30 warning");
        for (const auto& i : issues) check(i.severity != RoadIssue::Severity::Error, "no errors: " + i.message);
        check(project.package_name() == "Editor-Test-Campaign", "package name");

        // Directory package (roads only) and ZIP package (with ROADS.LZS).
        const fs::path dir_pkg = project.publish(root, CampaignProject::PackageKind::Directory);
        check(fs::exists(dir_pkg / "CAMPAIGN.JSON") && fs::exists(dir_pkg / "ROAD01.RO"), "directory package");
        check_throws([&] { project.publish(root, CampaignProject::PackageKind::Directory); }, "no silent replace");
        project.publish(root, CampaignProject::PackageKind::Directory, {}, true);

        CampaignProject zipped = project;
        zipped.manifest.name = "Editor Test Zip";
        zipped.pack_roads_archive = true;
        check_throws([&] { zipped.publish(root, CampaignProject::PackageKind::Zip); }, "packing needs base archive");
        const fs::path zip_pkg = zipped.publish(root, CampaignProject::PackageKind::Zip, base_archive);
        check(fs::exists(zip_pkg) && zip_pkg.extension() == ".zip", "zip package");
        check_throws([&] { project.write(root / "base", CampaignProject::PackageKind::Directory); },
                     "write into distribution refused");

        GameLibrary lib({root});
        lib.scan();
        std::size_t campaigns = 0;
        for (const auto& e : lib.entries()) {
            if (!e.campaign) continue;
            ++campaigns;
            check(e.base_entry_id == base_id, "campaign bound to base: " + e.title);
            check(e.report.playable(), "campaign playable: " + e.title);
            for (const auto& n : e.report.notes) {
                check(n.find("failed") == std::string::npos && n.find("invalid") == std::string::npos,
                      "campaign note: " + n);
            }
            check(e.provider != nullptr, "campaign provider");
            if (!e.provider) continue;
            const auto roads = decode_roads_archive(e.provider->read_required("ROADS.LZS"));
            check(roads.size() == originals.size(), "campaign archive keeps 31 entries");
            for (std::size_t i = 0; i < 3 && i + 1 < roads.size(); ++i) {
                RoadDocument expect = edited[i];
                normalize_road_cells(expect);
                check(roads[i + 1] == expect, "campaign road " + std::to_string(i + 1));
            }
            check(roads.size() > 4 && roads[4] == originals[4] && roads[0] == originals[0],
                  "untouched base roads kept");
            check(e.title == "Editor Test Campaign" || e.title == "Editor Test Zip", "campaign title");
        }
        check(campaigns == 2, "two campaigns recognized (" + std::to_string(campaigns) + ")");

        // Load both packages back.
        const CampaignProject from_dir = CampaignProject::load(dir_pkg);
        check(from_dir.manifest.name == "Editor Test Campaign" && from_dir.manifest.version == "1.2" &&
                  from_dir.roads.size() == 3 && !from_dir.pack_roads_archive,
              "load directory package");
        for (std::size_t i = 0; i < from_dir.roads.size(); ++i) {
            check(from_dir.roads[i].road == edited[i], "loaded road " + std::to_string(i + 1));
        }
        const CampaignProject from_zip = CampaignProject::load(zip_pkg);
        check(from_zip.manifest.name == "Editor Test Zip" && from_zip.roads.size() == 3 && from_zip.pack_roads_archive,
              "load zip package");
        check(from_zip.manifest_json().find("ROAD03.RO") != std::string::npos, "manifest lists roads");

        // Road list editing.
        CampaignProject edit = from_dir;
        check(edit.move_road(2, 0) && edit.roads[0].file_name == "ROAD03.RO", "move road");
        edit.renumber_files();
        check(edit.roads[0].file_name == "ROAD01.RO" && edit.roads[0].road == edited[2], "renumber");
        check(edit.remove_road(1) && edit.roads.size() == 2 && !edit.remove_road(5), "remove road");

        if (failures) return 1;
        std::cout << "PASS editor-campaign campaigns=" << campaigns << " roads=3\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: exception: " << e.what() << '\n';
        return 1;
    }
}
