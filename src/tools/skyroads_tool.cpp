// skyroads-tool: library, edition and road-format utilities.
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "asset_provider.hpp"
#include "edition.hpp"
#include "library.hpp"
#include "road_format.hpp"

using namespace skyroads;
namespace fs = std::filesystem;

namespace {

std::vector<std::uint8_t> read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + p.string());
    return {std::istreambuf_iterator<char>(in), {}};
}
void write_file(const fs::path& p, const std::vector<std::uint8_t>& b) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
    if (!out) throw std::runtime_error("cannot write " + p.string());
}

std::shared_ptr<const AssetProvider> open_any(const std::string& spec) {
    const auto bang = spec.find("!/");
    if (bang != std::string::npos) return open_zip_provider(spec.substr(0, bang), spec.substr(bang + 2));
    if (fs::is_directory(spec)) return open_directory_provider(spec);
    return open_zip_provider(spec, "");
}

Json report_json(const LibraryEntry& e) {
    Json j = Json::object();
    j["id"] = e.id;
    j["title"] = e.title;
    j["subtitle"] = e.subtitle;
    j["source"] = e.source_label();
    j["campaign"] = e.campaign;
    j["profile"] = e.report.profile ? e.report.profile->id : "";
    j["compatibility"] = to_string(e.report.compatibility);
    j["roads"] = std::uint64_t(e.report.road_count);
    j["executable"] = e.report.executable;
    Json notes = Json::array();
    for (const auto& n : e.report.notes) notes.push_back(n);
    for (const auto& m : e.report.missing) notes.push_back("missing " + m);
    j["notes"] = notes;
    return j;
}

int usage() {
    std::cerr <<
        "usage: skyroads-tool <command> ...\n"
        "  library [--json] <dir|zip>...      scan library folders\n"
        "  identify <dir|zip[!/prefix]>       identify one distribution\n"
        "  roads-export <dist> <out-dir>      write every road as .RO\n"
        "  roads-pack <out.lzs> <a.ro>...     pack .RO files (first = attract road)\n"
        "  roads-roundtrip <dist>             decode/encode/decode ROADS.LZS\n";
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) return usage();
        const std::string cmd = argv[1];
        if (cmd == "library") {
            bool json = false;
            std::vector<fs::path> roots;
            for (int i = 2; i < argc; ++i) {
                if (std::string(argv[i]) == "--json") json = true;
                else roots.emplace_back(argv[i]);
            }
            GameLibrary lib(roots);
            lib.scan();
            Json all = Json::array();
            for (const auto& e : lib.entries()) {
                if (json) {
                    all.push_back(report_json(e));
                } else {
                    std::cout << e.id.substr(0, 12) << "  " << e.title << " — " << e.subtitle << "  ["
                              << to_string(e.report.compatibility) << ", " << e.report.road_count
                              << " roads]\n      " << e.source_label() << '\n';
                    for (const auto& n : e.report.notes) std::cout << "      note: " << n << '\n';
                }
            }
            if (json) std::cout << all.dump() << '\n';
            return 0;
        }
        if (cmd == "identify" && argc == 3) {
            auto p = open_any(argv[2]);
            const auto r = identify_installation(*p);
            LibraryEntry e;
            e.source = argv[2];
            e.report = r;
            e.id = r.content_id;
            e.title = r.profile ? r.profile->title : "?";
            Json j = report_json(e);
            Json files = Json::array();
            for (const auto& f : r.files) {
                Json fj = Json::object();
                fj["name"] = f.name;
                fj["size"] = f.size;
                fj["sha256"] = f.sha256;
                files.push_back(fj);
            }
            j["files"] = files;
            std::cout << j.dump() << '\n';
            return r.playable() ? 0 : 1;
        }
        if (cmd == "roads-export" && argc == 4) {
            auto p = open_any(argv[2]);
            const auto roads = decode_roads_archive(p->read_required("ROADS.LZS"));
            fs::create_directories(argv[3]);
            for (std::size_t i = 0; i < roads.size(); ++i) {
                char name[32];
                std::snprintf(name, sizeof name, "ROAD%02zu.RO", i);
                write_file(fs::path(argv[3]) / name, write_ro(roads[i]));
            }
            std::cout << "exported " << roads.size() << " roads\n";
            return 0;
        }
        if (cmd == "roads-pack" && argc >= 4) {
            std::vector<RoadDocument> roads;
            for (int i = 3; i < argc; ++i) {
                RoadDocument r = parse_ro(read_file(argv[i]));
                normalize_road_cells(r);
                roads.push_back(std::move(r));
            }
            write_file(argv[2], build_roads_archive(roads));
            std::cout << "packed " << roads.size() << " roads\n";
            return 0;
        }
        if (cmd == "roads-roundtrip" && argc == 3) {
            auto p = open_any(argv[2]);
            const auto original = p->read_required("ROADS.LZS");
            const auto roads = decode_roads_archive(original);
            const auto packed = build_roads_archive(roads);
            const auto again = decode_roads_archive(packed);
            const bool ok = again == roads;
            std::cout << "roads=" << roads.size() << " original_bytes=" << original.size()
                      << " repacked_bytes=" << packed.size()
                      << " byte_identical=" << (packed == original ? "yes" : "no")
                      << " semantic_equal=" << (ok ? "yes" : "no") << '\n';
            return ok ? 0 : 1;
        }
        return usage();
    } catch (const std::exception& error) {
        std::cerr << "skyroads-tool: " << error.what() << '\n';
        return 1;
    }
}
