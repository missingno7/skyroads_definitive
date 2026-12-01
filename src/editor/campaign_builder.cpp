#include "campaign_builder.hpp"

#include <algorithm>
#include <cstdio>
#include <set>
#include <stdexcept>
#include <system_error>

#include "asset_provider.hpp"
#include "editor_document.hpp"
#include "json.hpp"

namespace skyroads {

namespace {

std::string upper(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    }
    return s;
}

bool is_zip_path(const std::filesystem::path& p) { return upper(p.extension().string()) == ".ZIP"; }

std::unique_ptr<AssetProvider> open_package(const std::filesystem::path& package) {
    std::error_code ec;
    if (std::filesystem::is_directory(package, ec)) return open_directory_provider(package);
    if (!is_zip_path(package)) throw std::runtime_error("campaign package must be a directory or .zip");
    // The manifest may live at the archive root or in one subdirectory.
    for (const auto& prefix : zip_directory_prefixes(package)) {
        auto p = open_zip_provider(package, prefix);
        if (p->exists(kCampaignManifestName)) return p;
    }
    throw std::runtime_error("no " + std::string(kCampaignManifestName) + " in " + package.string());
}

} // namespace

std::string campaign_road_file_name(std::size_t number) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "ROAD%02u.RO", unsigned(number));
    return buf;
}

CampaignProject::CampaignProject() {
    manifest.name = "New campaign";
    manifest.version = "1.0";
    manifest.base_edition = "classic-en";
}

CampaignProject CampaignProject::load(const std::filesystem::path& package) {
    const auto provider = open_package(package);
    CampaignProject p;
    const auto text = provider->read_required(kCampaignManifestName);
    p.manifest = CampaignManifest::parse(std::string(text.begin(), text.end()));
    if (!p.manifest.road_files.empty()) {
        for (const auto& name : p.manifest.road_files) {
            RoadDocument road = parse_ro(provider->read_required(name));
            road.name = std::filesystem::path(name).stem().string();
            p.roads.push_back({upper(name), std::move(road)});
        }
        p.pack_roads_archive = provider->exists("ROADS.LZS");
    } else if (provider->exists("ROADS.LZS")) {
        const auto all = decode_roads_archive(provider->read_required("ROADS.LZS"));
        for (std::size_t i = 1; i < all.size(); ++i) {
            RoadDocument road = all[i];
            road.name = "road " + std::to_string(i);
            p.roads.push_back({campaign_road_file_name(i), std::move(road)});
        }
        p.pack_roads_archive = true;
    }
    return p;
}

std::size_t CampaignProject::add_road(RoadDocument road) {
    std::set<std::string> used;
    for (const auto& r : roads) used.insert(upper(r.file_name));
    std::size_t n = roads.size() + 1;
    while (used.count(campaign_road_file_name(n))) ++n;
    roads.push_back({campaign_road_file_name(n), std::move(road)});
    return roads.size() - 1;
}

bool CampaignProject::remove_road(std::size_t index) {
    if (index >= roads.size()) return false;
    roads.erase(roads.begin() + std::ptrdiff_t(index));
    return true;
}

bool CampaignProject::move_road(std::size_t from, std::size_t to) {
    if (from >= roads.size() || to >= roads.size()) return false;
    CampaignRoad r = std::move(roads[from]);
    roads.erase(roads.begin() + std::ptrdiff_t(from));
    roads.insert(roads.begin() + std::ptrdiff_t(to), std::move(r));
    return true;
}

void CampaignProject::renumber_files() {
    for (std::size_t i = 0; i < roads.size(); ++i) roads[i].file_name = campaign_road_file_name(i + 1);
}

std::string CampaignProject::manifest_json() const {
    CampaignManifest m = manifest;
    m.road_files.clear();
    for (const auto& r : roads) m.road_files.push_back(r.file_name);
    Json j = m.to_json();
    if (manifest.raw.is_object()) {
        for (const auto& [key, value] : manifest.raw.members()) {
            if (!j.contains(key)) j[key] = value;
        }
    }
    return j.dump(2) + "\n";
}

std::vector<std::pair<std::string, std::vector<std::uint8_t>>> CampaignProject::package_files(
    const std::vector<std::uint8_t>& base_roads_archive) const {
    for (const auto& issue : validate(base_roads_archive)) {
        if (issue.severity == RoadIssue::Severity::Error) {
            throw std::runtime_error("cannot build campaign: " + issue.message);
        }
    }
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> files;
    const std::string json = manifest_json();
    files.emplace_back(kCampaignManifestName, std::vector<std::uint8_t>(json.begin(), json.end()));
    std::vector<RoadDocument> docs;
    for (const auto& r : roads) {
        files.emplace_back(upper(r.file_name), write_ro(r.road));
        docs.push_back(r.road);
    }
    if (pack_roads_archive) {
        for (auto& d : docs) normalize_road_cells(d);
        files.emplace_back("ROADS.LZS", build_roads_archive_from(base_roads_archive, docs));
    }
    return files;
}

std::vector<RoadIssue> CampaignProject::validate(const std::vector<std::uint8_t>& base_roads_archive) const {
    using S = RoadIssue::Severity;
    std::vector<RoadIssue> issues;
    if (manifest.name.empty()) issues.push_back({S::Error, "campaign needs a name", 0, 0});
    if (roads.empty()) issues.push_back({S::Error, "campaign has no roads", 0, 0});
    if (roads.size() > kPlayableLevelCount) {
        issues.push_back({S::Warning, "more than 30 roads: the original road grid shows only 30", 0, 0});
    } else if (!roads.empty() && roads.size() < kPlayableLevelCount) {
        issues.push_back({S::Warning, std::to_string(roads.size()) +
                                          " roads: the remaining grid slots keep the base edition's roads", 0, 0});
    }
    std::set<std::string> names;
    for (std::size_t i = 0; i < roads.size(); ++i) {
        const std::string n = upper(roads[i].file_name);
        const std::string label = "road " + std::to_string(i + 1) + " (" + n + "): ";
        bool flat = !n.empty() && n.find('/') == std::string::npos && n.find('\\') == std::string::npos;
        if (!flat) issues.push_back({S::Error, label + "file name must be a flat name", i + 1, 0});
        if (n == upper(kCampaignManifestName) || n == "ROADS.LZS") {
            issues.push_back({S::Error, label + "reserved file name", i + 1, 0});
        }
        if (!names.insert(n).second) issues.push_back({S::Error, label + "duplicate file name", i + 1, 0});
        const auto dot = n.find('.');
        if (dot == std::string::npos ? n.size() > 8 : (dot > 8 || n.size() - dot - 1 > 3)) {
            issues.push_back({S::Warning, label + "not a DOS 8.3 name", i + 1, 0});
        }
        for (const auto& issue : validate_road(roads[i].road)) {
            issues.push_back({issue.severity, label + issue.message, i + 1, issue.lane});
        }
    }
    if (pack_roads_archive) {
        if (base_roads_archive.empty()) {
            issues.push_back({S::Error, "packing ROADS.LZS needs the base edition's ROADS.LZS", 0, 0});
        } else {
            bool errors = false;
            for (const auto& i : issues) errors = errors || i.severity == S::Error;
            if (!errors) {
                try {
                    std::vector<RoadDocument> docs;
                    for (const auto& r : roads) docs.push_back(r.road);
                    for (auto& d : docs) normalize_road_cells(d);
                    const auto archive = build_roads_archive_from(base_roads_archive, docs);
                    (void)archive;
                } catch (const std::exception& e) {
                    issues.push_back({S::Error, std::string("ROADS.LZS: ") + e.what(), 0, 0});
                }
            }
        }
    }
    return issues;
}

std::string CampaignProject::package_name() const {
    std::string out;
    for (const char c : manifest.name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                        c == '_';
        if (ok) out += c;
        else if (!out.empty() && out.back() != '-') out += '-';
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out.empty() ? std::string("campaign") : out;
}

void CampaignProject::write(const std::filesystem::path& target, PackageKind kind,
                            const std::vector<std::uint8_t>& base_roads_archive) const {
    const auto files = package_files(base_roads_archive);
    std::error_code ec;
    const auto parent = target.has_parent_path() ? target.parent_path() : std::filesystem::path(".");
    if (kind == PackageKind::Zip) {
        if (looks_like_distribution(parent)) {
            throw std::runtime_error("refusing to write into a game distribution: " + parent.string());
        }
        std::filesystem::create_directories(parent, ec);
        const auto tmp = std::filesystem::path(target.string() + ".tmp~");
        write_zip_stored(tmp, files);
        std::filesystem::rename(tmp, target, ec);
        if (ec) {
            std::filesystem::remove(target, ec);
            std::filesystem::rename(tmp, target, ec);
            if (ec) throw std::runtime_error("cannot replace " + target.string());
        }
        return;
    }
    if (std::filesystem::exists(target, ec)) {
        if (!std::filesystem::is_directory(target, ec)) {
            throw std::runtime_error("campaign target is not a directory: " + target.string());
        }
        if (looks_like_distribution(target)) {
            throw std::runtime_error("refusing to write into a game distribution: " + target.string());
        }
        bool empty = std::filesystem::directory_iterator(target, ec) == std::filesystem::directory_iterator();
        bool campaign = std::filesystem::exists(target / kCampaignManifestName, ec);
        if (!empty && !campaign) {
            throw std::runtime_error("campaign target directory is not empty: " + target.string());
        }
    }
    std::filesystem::create_directories(target, ec);
    for (const auto& [name, bytes] : files) write_file_atomic(target / name, bytes);
}

std::filesystem::path CampaignProject::publish(const std::filesystem::path& library_root, PackageKind kind,
                                               const std::vector<std::uint8_t>& base_roads_archive,
                                               bool replace) const {
    std::error_code ec;
    if (!std::filesystem::is_directory(library_root, ec)) {
        throw std::runtime_error("library root is not a directory: " + library_root.string());
    }
    std::filesystem::path target = library_root / package_name();
    if (kind == PackageKind::Zip) target += ".zip";
    if (std::filesystem::exists(target, ec) && !replace) {
        throw std::runtime_error("a package already exists at " + target.string());
    }
    write(target, kind, base_roads_archive);
    return target;
}

} // namespace skyroads
