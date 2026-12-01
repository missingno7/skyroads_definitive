#include "library.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <system_error>

#include "hash.hpp"
#include "road_format.hpp"

namespace skyroads {

namespace {

std::string upper(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    }
    return s;
}

std::string lower_ext(const std::filesystem::path& p) {
    std::string e = p.extension().string();
    for (char& c : e) {
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    }
    return e;
}

bool has_name(const std::filesystem::path& dir, const char* name) {
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (e.is_regular_file(ec) && upper(e.path().filename().string()) == name) return true;
    }
    return false;
}

std::string language_name(const std::string& code) {
    if (code == "en") return "English";
    if (code == "de") return "German";
    if (code == "fr") return "French";
    return code.empty() ? "Unknown language" : code;
}

void describe(LibraryEntry& e) {
    const EditionProfile* p = e.report.profile;
    if (e.campaign) {
        e.title = e.manifest.name.empty() ? "Untitled campaign" : e.manifest.name;
        e.subtitle = "Campaign" + (e.manifest.author.empty() ? std::string() : " by " + e.manifest.author) +
                     (e.manifest.version.empty() ? std::string() : ", v" + e.manifest.version);
        return;
    }
    if (p == nullptr) {
        e.title = e.source.filename().string();
        e.subtitle = "Incomplete distribution";
        return;
    }
    e.title = p->title;
    std::string s = p->edition;
    if (!p->version.empty()) s += " " + p->version;
    s += ", " + language_name(p->language);
    if (p->year) s += ", " + std::to_string(p->year);
    e.subtitle = s;
}

} // namespace

std::string LibraryEntry::source_label() const {
    return zip_prefix.empty() ? source.string() : source.string() + "!/" + zip_prefix;
}

CampaignManifest CampaignManifest::parse(const std::string& text) {
    CampaignManifest m;
    m.raw = Json::parse(text);
    const Json& j = m.raw;
    if (!j.is_object()) throw std::runtime_error("campaign manifest must be a JSON object");
    const std::string format = j["format"].as_string(kCampaignFormat);
    if (format != kCampaignFormat) throw std::runtime_error("unsupported campaign format: " + format);
    m.name = j["name"].as_string("");
    m.author = j["author"].as_string("");
    m.description = j["description"].as_string("");
    m.version = j["version"].as_string("");
    m.base_edition = j["base_edition"].as_string("classic-en");
    m.base_content_id = j["base_content_id"].as_string("");
    m.preview = j["preview"].as_string("");
    m.preview_road = int(j["preview_road"].as_int(1));
    for (const auto& r : j["roads"].items()) m.road_files.push_back(r.as_string());
    if (m.name.empty()) throw std::runtime_error("campaign manifest needs a name");
    return m;
}

Json CampaignManifest::to_json() const {
    Json j = Json::object();
    j["format"] = kCampaignFormat;
    j["name"] = name;
    j["author"] = author;
    j["description"] = description;
    j["version"] = version;
    j["base_edition"] = base_edition;
    if (!base_content_id.empty()) j["base_content_id"] = base_content_id;
    if (!road_files.empty()) {
        Json roads = Json::array();
        for (const auto& r : road_files) roads.push_back(r);
        j["roads"] = roads;
    }
    if (!preview.empty()) j["preview"] = preview;
    j["preview_road"] = preview_road;
    return j;
}

GameLibrary::GameLibrary(std::vector<std::filesystem::path> roots) : roots_(std::move(roots)) {}

void GameLibrary::set_roots(std::vector<std::filesystem::path> roots) { roots_ = std::move(roots); }

void GameLibrary::add_external(std::shared_ptr<const AssetProvider> provider,
                               std::filesystem::path label) {
    external_.emplace_back(std::move(provider), std::move(label));
}

void GameLibrary::scan() {
    entries_.clear();
    pending_campaigns_.clear();
    for (const auto& [provider, label] : external_) {
        try {
            add_candidate(provider, label, {});
        } catch (const std::exception& error) {
            LibraryEntry e;
            e.source = label;
            e.report.notes.push_back(error.what());
            describe(e);
            entries_.push_back(std::move(e));
        }
    }
    for (const auto& root : roots_) {
        std::error_code ec;
        if (std::filesystem::is_directory(root, ec)) {
            scan_directory(root, 0);
        } else if (std::filesystem::is_regular_file(root, ec) && lower_ext(root) == ".zip") {
            scan_archive(root);
        }
    }
    resolve_campaigns();
    std::stable_sort(entries_.begin(), entries_.end(), [](const LibraryEntry& a, const LibraryEntry& b) {
        if (a.campaign != b.campaign) return !a.campaign;
        const int ya = a.report.profile ? a.report.profile->year : 0;
        const int yb = b.report.profile ? b.report.profile->year : 0;
        if (a.title != b.title) return a.title < b.title;
        if (ya != yb) return ya < yb;
        return a.subtitle < b.subtitle;
    });
}

void GameLibrary::scan_directory(const std::filesystem::path& dir, int depth) {
    std::error_code ec;
    if (has_name(dir, "ROADS.LZS") || has_name(dir, kCampaignManifestName)) {
        try {
            add_candidate(std::shared_ptr<const AssetProvider>(open_directory_provider(dir)), dir, {});
        } catch (const std::exception& error) {
            LibraryEntry e;
            e.source = dir;
            e.report.notes.push_back(error.what());
            describe(e);
            entries_.push_back(std::move(e));
        }
    }
    if (depth >= 4) return;
    std::vector<std::filesystem::path> children;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (e.is_directory(ec)) {
            children.push_back(e.path());
        } else if (e.is_regular_file(ec) && lower_ext(e.path()) == ".zip") {
            children.push_back(e.path());
        }
    }
    std::sort(children.begin(), children.end());
    for (const auto& c : children) {
        if (std::filesystem::is_directory(c, ec)) scan_directory(c, depth + 1);
        else scan_archive(c);
    }
}

void GameLibrary::scan_archive(const std::filesystem::path& archive) {
    std::vector<std::string> prefixes;
    try {
        prefixes = zip_directory_prefixes(archive);
    } catch (const std::exception&) {
        return;  // not a readable ZIP; ignore silently like any other file
    }
    for (const auto& prefix : prefixes) {
        try {
            auto provider = std::shared_ptr<const AssetProvider>(open_zip_provider(archive, prefix));
            if (!provider->exists("ROADS.LZS") && !provider->exists(kCampaignManifestName)) continue;
            add_candidate(provider, archive, prefix);
        } catch (const std::exception& error) {
            LibraryEntry e;
            e.source = archive;
            e.zip_prefix = prefix;
            e.report.notes.push_back(error.what());
            describe(e);
            entries_.push_back(std::move(e));
        }
    }
}

void GameLibrary::add_candidate(std::shared_ptr<const AssetProvider> provider,
                                const std::filesystem::path& source, const std::string& prefix) {
    LibraryEntry e;
    e.source = source;
    e.zip_prefix = prefix;
    std::vector<std::uint8_t> manifest;
    if (provider->read(kCampaignManifestName, manifest)) {
        e.campaign = true;
        e.provider = provider;  // campaign overlay only; base bound later
        try {
            e.manifest = CampaignManifest::parse(std::string(manifest.begin(), manifest.end()));
        } catch (const std::exception& error) {
            e.report.notes.push_back(std::string("invalid manifest: ") + error.what());
            describe(e);
            entries_.push_back(std::move(e));
            return;
        }
        pending_campaigns_.push_back(std::move(e));
        return;
    }
    e.provider = provider;
    e.report = identify_installation(*provider);
    e.id = e.report.content_id;
    describe(e);
    entries_.push_back(std::move(e));
}

void GameLibrary::resolve_campaigns() {
    for (auto& c : pending_campaigns_) {
        const LibraryEntry* base = nullptr;
        for (const auto& e : entries_) {
            if (e.campaign || !e.report.playable()) continue;
            if (!c.manifest.base_content_id.empty()) {
                if (e.report.content_id == c.manifest.base_content_id) { base = &e; break; }
            } else if (e.report.profile && e.report.profile->id == c.manifest.base_edition) {
                base = &e;
                break;
            }
        }
        std::shared_ptr<const AssetProvider> overlay = c.provider;
        if (base == nullptr) {
            c.report.notes.push_back("required base edition '" + c.manifest.base_edition +
                                     "' is not in the library");
            c.id = sha256_hex(std::vector<std::uint8_t>(c.manifest.name.begin(), c.manifest.name.end()));
            describe(c);
            entries_.push_back(std::move(c));
            continue;
        }
        c.base_entry_id = base->id;
        // Editor-format roads listed in the manifest are packed into a
        // ROADS.LZS that shadows the base's.
        if (!c.manifest.road_files.empty()) {
            try {
                std::vector<RoadDocument> roads;
                for (const auto& name : c.manifest.road_files) {
                    roads.push_back(parse_ro(overlay->read_required(name)));
                }
                std::vector<std::uint8_t> base_roads = base->provider->read_required("ROADS.LZS");
                auto memory = std::make_shared<MemoryAssetProvider>("campaign-roads");
                memory->put("ROADS.LZS", build_roads_archive_from(base_roads, roads));
                overlay = std::make_shared<OverlayAssetProvider>(overlay, memory);
            } catch (const std::exception& error) {
                c.report.notes.push_back(std::string("road build failed: ") + error.what());
            }
        }
        c.provider = std::make_shared<OverlayAssetProvider>(base->provider, overlay);
        const auto notes = c.report.notes;
        c.report = identify_installation(*c.provider);
        c.report.notes.insert(c.report.notes.begin(), notes.begin(), notes.end());
        if (c.report.profile && c.report.profile->id == "compatible") {
            c.report.profile = base->report.profile;  // inherits base rules
        }
        if (c.report.compatibility == Compatibility::Known || c.report.compatibility == Compatibility::Verified) {
            c.report.compatibility = Compatibility::Compatible;
        }
        Sha256 id;
        id.update("campaign:" + c.manifest.name + ":" + c.report.content_id);
        c.id = id.finish_hex();
        describe(c);
        entries_.push_back(std::move(c));
    }
    pending_campaigns_.clear();
}

const LibraryEntry* GameLibrary::find(const std::string& key) const {
    if (key.empty()) return nullptr;
    for (const auto& e : entries_) {
        if (e.id == key) return &e;
    }
    if (key.size() >= 8) {
        for (const auto& e : entries_) {
            if (e.id.compare(0, key.size(), key) == 0) return &e;
        }
    }
    for (const auto& e : entries_) {
        if (!e.campaign && e.report.profile && e.report.profile->id == key && e.report.playable()) return &e;
    }
    std::error_code ec;
    const auto wanted = std::filesystem::weakly_canonical(key, ec);
    for (const auto& e : entries_) {
        const auto have = std::filesystem::weakly_canonical(e.source, ec);
        if (!ec && have == wanted) return &e;
    }
    return nullptr;
}

std::filesystem::path GameLibrary::import(const std::filesystem::path& source) {
    if (roots_.empty()) throw std::runtime_error("no library folder configured");
    const auto& root = roots_.front();
    std::filesystem::create_directories(root);
    std::filesystem::path name = source.filename();
    if (name.empty()) name = source.parent_path().filename();
    std::filesystem::path dest = root / name;
    for (int n = 2; std::filesystem::exists(dest); ++n) {
        dest = root / (name.stem().string() + "-" + std::to_string(n) + name.extension().string());
    }
    if (std::filesystem::is_directory(source)) {
        std::filesystem::copy(source, dest, std::filesystem::copy_options::recursive);
    } else {
        std::filesystem::copy_file(source, dest);
    }
    return dest;
}

UserDataStore::UserDataStore(std::filesystem::path root) : root_(std::move(root)) {}

std::filesystem::path UserDataStore::installation_dir(const LibraryEntry& entry) const {
    const std::string key = entry.id.size() > 16 ? entry.id.substr(0, 16) : entry.id;
    const auto dir = root_ / (entry.campaign ? "campaigns" : "installations") / key;
    std::filesystem::create_directories(dir);
    const auto info = dir / "info.json";
    Json j = Json::object();
    j["id"] = entry.id;
    j["title"] = entry.title;
    j["subtitle"] = entry.subtitle;
    j["last_source"] = entry.source_label();
    std::ofstream(info, std::ios::trunc) << j.dump() << '\n';
    return dir;
}

} // namespace skyroads
