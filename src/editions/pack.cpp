#include "pack.hpp"

#include "file_format.hpp"

#include <algorithm>
#include <cstdio>
#include <random>
#include <set>
#include <stdexcept>
#include <system_error>

#include "editor_document.hpp"
#include "hash.hpp"

namespace skyroads {

namespace {

std::string upper(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    }
    return s;
}

std::vector<std::uint8_t> bytes_of(const std::string& text) { return {text.begin(), text.end()}; }

std::string text_of(const std::vector<std::uint8_t>& bytes) { return {bytes.begin(), bytes.end()}; }

std::string map_id(std::size_t number) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "M%04u", unsigned(number));
    return buf;
}

bool is_zip(const std::filesystem::path& p) { return upper(p.extension().string()) == ".ZIP"; }

std::unique_ptr<AssetProvider> open_package(const std::filesystem::path& package) {
    std::error_code ec;
    if (std::filesystem::is_directory(package, ec)) return open_directory_provider(package);
    if (!is_zip(package)) throw std::runtime_error("a pack is a folder or a .zip");
    for (const auto& prefix : zip_directory_prefixes(package)) {
        auto p = open_zip_provider(package, prefix);
        if (Pack::is_package(*p)) return p;
    }
    throw std::runtime_error("no pack in " + package.filename().string());
}

// skyroads-campaign/1: a name, a base edition and ROADxx.RO files (or a
// packed ROADS.LZS) that replaced the base game's roads 1..N. Read as a
// pack whose maps keep the worlds of their old positions.
Pack read_legacy_campaign(const AssetProvider& provider) {
    const Json j = Json::parse(text_of(provider.read_required(kLegacyCampaignManifestName)));
    if (!j.is_object()) throw std::runtime_error("CAMPAIGN.JSON is not a JSON object");
    Pack p;
    p.raw = Json::object();
    p.details.name = j["name"].as_string("");
    if (p.details.name.empty()) throw std::runtime_error("the campaign has no name");
    p.details.author = j["author"].as_string("");
    p.details.description = j["description"].as_string("");
    p.details.version = j["version"].as_string("1.0");
    p.details.base_edition = j["base_edition"].as_string("classic-en");
    p.details.base_content_id = j["base_content_id"].as_string("");
    // Stable identity for an old package: its name.
    Sha256 id;
    id.update("campaign:" + p.details.name);
    p.details.id = id.finish_hex().substr(0, 16);

    std::vector<RoadDocument> roads;
    if (j["roads"].is_array() && j["roads"].size() > 0) {
        for (const Json& name : j["roads"].items()) {
            RoadDocument road = parse_ro(provider.read_required(name.as_string("")));
            roads.push_back(std::move(road));
        }
    } else if (provider.exists("ROADS.LZS")) {
        auto all = decode_roads_archive(provider.read_required("ROADS.LZS"));
        for (std::size_t i = 1; i < all.size(); ++i) {
            if (all[i].present) roads.push_back(std::move(all[i]));
        }
    }
    for (std::size_t i = 0; i < roads.size(); ++i) {
        PackLook look;
        look.world = int(std::min<std::size_t>(i / 3, kPackWorlds - 1));
        p.add_map(std::move(roads[i]), "Road " + std::to_string(i + 1), look);
    }
    return p;
}

} // namespace

std::string new_pack_id() {
    std::random_device rd;
    std::mt19937_64 rng((std::uint64_t(rd()) << 32) ^ rd());
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(rng()));
    return buf;
}

std::filesystem::path unused_pack_folder(const std::filesystem::path& root, const std::string& name) {
    std::string base;
    for (const char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                        c == '_' || c == ' ';
        if (ok) base += c;
    }
    while (!base.empty() && base.back() == ' ') base.pop_back();
    if (base.empty()) base = "Pack";
    std::error_code ec;
    std::filesystem::path folder = root / base;
    for (int n = 2; std::filesystem::exists(folder, ec); ++n) folder = root / (base + " " + std::to_string(n));
    return folder;
}

Pack Pack::create(const std::string& name) {
    Pack p;
    p.details.id = new_pack_id();
    p.details.name = name;
    p.raw = Json::object();
    return p;
}

bool Pack::is_package(const AssetProvider& provider) {
    return provider.exists(kPackManifestName) || provider.exists(kLegacyCampaignManifestName);
}

Pack Pack::read(const AssetProvider& provider) {
    if (!provider.exists(kPackManifestName)) return read_legacy_campaign(provider);
    const Json j = Json::parse(text_of(provider.read_required(kPackManifestName)));
    if (!j.is_object()) throw std::runtime_error("PACK.JSON is not a JSON object");
    const std::string format = j["format"].as_string("");
    const int version = format_version(format, kPackFormatName);
    if (version == 0) throw std::runtime_error("unsupported pack format: " + format);
    if (version > kPackFormatVersion) throw std::runtime_error(newer_version_message("this pack"));
    for (const Json& feature : j["requires"].items()) {
        const std::string name = feature.as_string("");
        bool known = false;
        for (const char* f : kPackFeatures) known = known || name == f;
        if (!known) throw std::runtime_error(newer_version_message("this pack (it needs " + name + ")"));
    }
    Pack p;
    p.raw = j;
    p.details.id = j["id"].as_string("");
    p.details.name = j["name"].as_string("");
    p.details.author = j["author"].as_string("");
    p.details.description = j["description"].as_string("");
    p.details.version = j["version"].as_string("1.0");
    p.details.base_edition = j["base_edition"].as_string("classic-en");
    p.details.base_content_id = j["base_content_id"].as_string("");
    if (p.details.id.empty()) throw std::runtime_error("the pack has no id");
    if (p.details.name.empty()) throw std::runtime_error("the pack has no name");
    std::set<std::string> ids;
    for (const Json& m : j["maps"].items()) {
        PackMap map;
        map.id = upper(m["id"].as_string(""));
        if (map.id.empty() || map.id.size() > 8 || !ids.insert(map.id).second) {
            throw std::runtime_error("bad map id: " + map.id);
        }
        map.raw = m;
        map.name = m["name"].as_string(map.id);
        map.road_file = upper(m["file"].as_string(""));
        if (!map.road_file.empty()) {
            const std::size_t dot = map.road_file.rfind('.');
            if (dot == std::string::npos || map.road_file.substr(dot) != ".RO") {
                throw std::runtime_error(newer_version_message("this pack (road file " + map.road_file + ")"));
            }
            if (map.road_file == map.id + ".RO") map.road_file.clear();
        }
        map.section = m["section"].as_string("");
        map.definitive_only = m["definitive_only"].as_bool(false);
        const Json& look = m["look"];
        map.look.world = int(std::clamp<std::int64_t>(look["world"].as_int(0), 0, kPackWorlds - 1));
        map.look.game = look["game"].as_string("");
        map.look.image = upper(look["image"].as_string(""));
        map.road = parse_ro(provider.read_required(map.file()));
        map.road.name = map.name;
        p.maps.push_back(std::move(map));
    }
    // Pictures: the title image and every custom background.
    std::vector<std::string> pictures;
    if (provider.exists(kPackTitleImage)) pictures.push_back(kPackTitleImage);
    for (const auto& m : p.maps) {
        if (!m.look.image.empty()) pictures.push_back(m.look.image);
    }
    for (const auto& name : pictures) {
        std::vector<std::uint8_t> bytes;
        if (provider.read(name, bytes)) p.files[name] = std::move(bytes);
    }
    return p;
}

Pack Pack::load(const std::filesystem::path& package) { return read(*open_package(package)); }

std::string Pack::next_map_id() const {
    std::size_t highest = 0;
    for (const auto& m : maps) {
        if (m.id.size() == 5 && m.id[0] == 'M') {
            highest = std::max<std::size_t>(highest, std::size_t(std::strtoul(m.id.c_str() + 1, nullptr, 10)));
        }
    }
    return map_id(highest + 1);
}

std::size_t Pack::add_map(RoadDocument road, std::string name, PackLook look, std::size_t at) {
    PackMap m;
    m.id = next_map_id();
    m.name = name.empty() ? "Map " + std::to_string(maps.size() + 1) : std::move(name);
    m.look = std::move(look);
    m.road = std::move(road);
    m.road.name = m.name;
    m.road.present = true;
    at = std::min(at, maps.size());
    maps.insert(maps.begin() + std::ptrdiff_t(at), std::move(m));
    return at;
}

namespace {
bool picture_used(const std::vector<PackMap>& maps, const std::string& name, std::size_t except) {
    for (std::size_t k = 0; k < maps.size(); ++k) {
        if (k != except && maps[k].look.image == name) return true;
    }
    return false;
}
} // namespace

bool Pack::remove_map(std::size_t index) {
    if (index >= maps.size()) return false;
    clear_map_picture(index);
    maps.erase(maps.begin() + std::ptrdiff_t(index));
    return true;
}

void Pack::set_map_picture(std::size_t index, std::vector<std::uint8_t> png) {
    PackMap& m = maps.at(index);
    std::string name = m.id + "BG.PNG";
    for (int n = 2; picture_used(maps, name, index); ++n) name = m.id + "BG" + std::to_string(n) + ".PNG";
    const std::string old = m.look.image;
    files[name] = std::move(png);
    m.look.image = name;
    if (!old.empty() && old != name && !picture_used(maps, old, maps.size())) files.erase(old);
}

void Pack::clear_map_picture(std::size_t index) {
    PackMap& m = maps.at(index);
    const std::string old = m.look.image;
    m.look.image.clear();
    if (!old.empty() && !picture_used(maps, old, maps.size())) files.erase(old);
}

bool Pack::move_map(std::size_t from, std::size_t to) {
    if (from >= maps.size() || to >= maps.size()) return false;
    PackMap m = std::move(maps[from]);
    maps.erase(maps.begin() + std::ptrdiff_t(from));
    maps.insert(maps.begin() + std::ptrdiff_t(to), std::move(m));
    return true;
}

std::size_t Pack::duplicate_map(std::size_t index) {
    const PackMap& m = maps.at(index);
    const std::size_t at = add_map(m.road, m.name + " copy", m.look, index + 1);
    maps[at].definitive_only = m.definitive_only;
    return at;
}

const PackMap* Pack::find_map(const std::string& id) const {
    for (const auto& m : maps) {
        if (m.id == id) return &m;
    }
    return nullptr;
}

const std::vector<std::uint8_t>* Pack::title_image() const {
    const auto it = files.find(kPackTitleImage);
    return it == files.end() ? nullptr : &it->second;
}

std::vector<RoadIssue> Pack::validate() const {
    using S = RoadIssue::Severity;
    std::vector<RoadIssue> issues;
    if (details.name.empty()) issues.push_back({S::Error, "the pack needs a name", 0, 0});
    for (std::size_t i = 0; i < maps.size(); ++i) {
        const PackMap& m = maps[i];
        const std::string label = m.name + ": ";
        if (!m.look.image.empty() && !files.count(m.look.image)) {
            issues.push_back({S::Error, label + "background picture is missing", i + 1, 0});
        }
        for (const auto& issue : validate_road(m.road)) {
            // The original's limits only matter for maps meant to stay
            // within them.
            if (issue.severity == S::Warning && m.definitive_only) continue;
            issues.push_back({issue.severity, label + issue.message, i + 1, issue.lane});
        }
    }
    return issues;
}

std::string Pack::manifest_json() const {
    Json j = Json::object();
    j["format"] = kPackFormat;
    j["written_by"] = written_by();
    bool beyond_limits = false;
    for (const auto& m : maps) beyond_limits = beyond_limits || m.definitive_only;
    if (beyond_limits) {
        Json features = Json::array();
        features.push_back("definitive-limits");
        j["requires"] = features;
    }
    j["id"] = details.id;
    j["name"] = details.name;
    j["author"] = details.author;
    j["description"] = details.description;
    j["version"] = details.version;
    j["base_edition"] = details.base_edition;
    if (!details.base_content_id.empty()) j["base_content_id"] = details.base_content_id;
    Json list = Json::array();
    for (const auto& m : maps) {
        Json e = Json::object();
        e["id"] = m.id;
        e["name"] = m.name;
        if (!m.section.empty()) e["section"] = m.section;
        Json look = Json::object();
        look["world"] = m.look.world;
        if (!m.look.game.empty()) look["game"] = m.look.game;
        if (!m.look.image.empty()) look["image"] = m.look.image;
        const Json& raw_look = m.raw["look"];
        if (raw_look.is_object()) {
            for (const auto& [key, value] : raw_look.members()) {
                if (key != "game" && key != "image" && !look.contains(key)) look[key] = value;
            }
        }
        e["look"] = look;
        if (m.definitive_only) e["definitive_only"] = true;
        if (!m.road_file.empty()) e["file"] = m.road_file;
        if (m.raw.is_object()) {
            for (const auto& [key, value] : m.raw.members()) {
                // Keys this version writes itself (or drops) are not copied.
                if (key == "definitive_only" || key == "file" || key == "section") continue;
                if (!e.contains(key)) e[key] = value;
            }
        }
        list.push_back(e);
    }
    j["maps"] = list;
    if (raw.is_object()) {
        for (const auto& [key, value] : raw.members()) {
            // "requires" is worked out from the maps above, every time.
            if (key == "requires" || key == "base_content_id") continue;
            if (!j.contains(key)) j[key] = value;
        }
    }
    return j.dump(2) + "\n";
}

std::vector<std::pair<std::string, std::vector<std::uint8_t>>> Pack::package_files() const {
    for (const auto& issue : validate()) {
        if (issue.severity == RoadIssue::Severity::Error) throw std::runtime_error(issue.message);
    }
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> out;
    out.emplace_back(kPackManifestName, bytes_of(manifest_json()));
    for (const auto& m : maps) out.emplace_back(m.file(), write_ro(m.road));
    for (const auto& [name, bytes] : files) out.emplace_back(name, bytes);
    return out;
}

void Pack::save(const std::filesystem::path& folder) const {
    if (looks_like_distribution(folder)) {
        throw std::runtime_error("refusing to write into a game distribution");
    }
    const auto all = package_files();
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    std::set<std::string> keep;
    for (const auto& [name, bytes] : all) {
        write_file_atomic(folder / name, bytes);
        keep.insert(upper(name));
    }
    // Maps and pictures that left the pack.
    for (const auto& e : std::filesystem::directory_iterator(folder, ec)) {
        const std::string name = upper(e.path().filename().string());
        const std::string ext = upper(e.path().extension().string());
        if ((ext == ".RO" || ext == ".PNG") && !keep.count(name)) std::filesystem::remove(e.path(), ec);
    }
    // A converted old campaign: its manifest is replaced by PACK.JSON.
    std::filesystem::remove(folder / kLegacyCampaignManifestName, ec);
}

void Pack::save_map(const std::filesystem::path& folder, std::size_t index) const {
    if (looks_like_distribution(folder)) {
        throw std::runtime_error("refusing to write into a game distribution");
    }
    const PackMap& m = maps.at(index);
    for (const auto& issue : validate_road(m.road)) {
        if (issue.severity == RoadIssue::Severity::Error) throw std::runtime_error(issue.message);
    }
    write_file_atomic(folder / m.file(), write_ro(m.road));
    write_file_atomic(folder / kPackManifestName, bytes_of(manifest_json()));
}

void Pack::export_zip(const std::filesystem::path& zip) const {
    const auto all = package_files();
    std::error_code ec;
    if (zip.has_parent_path()) std::filesystem::create_directories(zip.parent_path(), ec);
    const auto tmp = std::filesystem::path(zip.string() + ".tmp~");
    write_zip_stored(tmp, all);
    std::filesystem::rename(tmp, zip, ec);
    if (ec) {
        std::filesystem::remove(zip, ec);
        std::filesystem::rename(tmp, zip, ec);
        if (ec) throw std::runtime_error("cannot write " + zip.filename().string());
    }
}

std::vector<std::string> Pack::dos_export_problems(const std::vector<std::uint8_t>& base_archive) const {
    std::vector<std::string> problems;
    if (maps.empty()) problems.push_back("the pack has no maps");
    if (maps.size() > kPlayableLevelCount) problems.push_back("the original game has room for 30 roads");
    for (const auto& m : maps) {
        for (const auto& issue : validate_road(m.road)) {
            problems.push_back(m.name + ": " + issue.message);
        }
        if (!m.look.image.empty() || !m.look.game.empty()) {
            problems.push_back(m.name + ": the original game can only show its own worlds");
        }
    }
    if (problems.empty()) {
        try {
            (void)dos_roads_archive(base_archive);
        } catch (const std::exception& e) {
            problems.push_back(e.what());
        }
    }
    return problems;
}

std::vector<std::uint8_t> Pack::dos_roads_archive(const std::vector<std::uint8_t>& base_archive) const {
    std::vector<RoadDocument> roads;
    for (const auto& m : maps) {
        RoadDocument r = m.road;
        normalize_road_cells(r);
        roads.push_back(std::move(r));
    }
    return build_roads_archive_from(base_archive, roads);
}

} // namespace skyroads
