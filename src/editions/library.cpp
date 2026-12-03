#include "library.hpp"

#include "file_format.hpp"

#include <algorithm>
#include <exception>
#include <system_error>

#include "file_io.hpp"
#include "hash.hpp"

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
        if (e.is_regular_file(ec) && upper(path_utf8(e.path().filename())) == name) return true;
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
    if (e.pack) {
        if (!e.pack_data) {
            e.title = e.source.filename().string();
            e.subtitle = "Pack can't be read";
            return;
        }
        const PackDetails& d = e.pack_data->details;
        e.title = d.name;
        const std::size_t n = e.pack_data->maps.size();
        e.subtitle = std::to_string(n) + (n == 1 ? " map" : " maps") +
                     (d.author.empty() ? std::string() : ", by " + d.author);
        return;
    }
    if (p == nullptr) {
        e.title = e.source.filename().string();
        e.subtitle = "Files missing";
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

GameLibrary::GameLibrary(std::vector<std::filesystem::path> roots) : roots_(std::move(roots)) {}

void GameLibrary::add_external(std::shared_ptr<const AssetProvider> provider,
                               std::filesystem::path label) {
    external_.emplace_back(std::move(provider), std::move(label));
}

void GameLibrary::scan() {
    entries_.clear();
    pending_packs_.clear();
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
    // Your own packs: each folder is one, and you can edit it.
    if (!user_packs_root_.empty()) {
        std::error_code ec;
        std::vector<std::filesystem::path> folders;
        for (const auto& e : std::filesystem::directory_iterator(user_packs_root_, ec)) {
            if (e.is_directory(ec)) folders.push_back(e.path());
        }
        std::sort(folders.begin(), folders.end());
        for (const auto& folder : folders) {
            const std::size_t before = pending_packs_.size();
            try {
                auto provider = std::shared_ptr<const AssetProvider>(open_directory_provider(folder));
                if (!Pack::is_package(*provider)) continue;
                add_candidate(provider, folder, {});
            } catch (const std::exception&) {
                continue;
            }
            if (pending_packs_.size() > before) pending_packs_.back().pack_folder = folder;
        }
    }
    resolve_packs();
    std::stable_sort(entries_.begin(), entries_.end(), [](const LibraryEntry& a, const LibraryEntry& b) {
        if (a.pack != b.pack) return !a.pack;
        const int ya = a.report.profile ? a.report.profile->year : 0;
        const int yb = b.report.profile ? b.report.profile->year : 0;
        if (a.title != b.title) return a.title < b.title;
        if (ya != yb) return ya < yb;
        return a.subtitle < b.subtitle;
    });
}

void GameLibrary::scan_directory(const std::filesystem::path& dir, int depth) {
    std::error_code ec;
    if (!user_packs_root_.empty() && dir == user_packs_root_) return;  // scanned on its own
    if (has_name(dir, "ROADS.LZS") || has_name(dir, kPackManifestName)) {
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
    std::vector<ZipFolder> folders;
    try {
        folders = open_zip_folders(archive);
    } catch (const std::exception&) {
        return;  // not a readable ZIP; ignore silently like any other file
    }
    for (const auto& [prefix, provider] : folders) {
        try {
            if (!provider->exists("ROADS.LZS") && !Pack::is_package(*provider)) continue;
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
    if (Pack::is_package(*provider)) {
        e.pack = true;
        try {
            e.pack_data = std::make_shared<const Pack>(Pack::read(*provider));
        } catch (const std::exception& error) {
            e.report.notes.push_back(std::string("pack can't be read: ") + error.what());
            describe(e);
            entries_.push_back(std::move(e));
            return;
        }
        pending_packs_.push_back(std::move(e));
        return;
    }
    e.provider = provider;
    e.report = identify_installation(*provider);
    e.id = e.report.content_id;
    describe(e);
    entries_.push_back(std::move(e));
}

// A pack plays on its base game: that game's art, sounds and rules, with
// the pack's own maps. Every release runs the same game (docs/accuracy/
// editions.md section 4.1), so when the edition a pack was made with is not
// in the library, another one plays it: a full release first, ideally of
// the same kind and language, then a demo, then the beta.
void GameLibrary::resolve_packs() {
    for (auto& p : pending_packs_) {
        const PackDetails& d = p.pack_data->details;
        const EditionProfile* wanted = find_edition_profile(d.base_edition);
        const LibraryEntry* base = nullptr;
        int best = -1;
        for (const auto& e : entries_) {
            if (e.pack || !e.report.playable()) continue;
            const EditionProfile* profile = e.report.profile;
            int score = 0;
            if (!d.base_content_id.empty() && e.report.content_id == d.base_content_id) {
                score = 10000;
            } else if (profile && profile->id == d.base_edition) {
                score = 5000;
            } else if (profile) {
                switch (profile->family) {
                case EditionFamily::Classic:
                case EditionFamily::XmasSpecial: score = 300; break;
                case EditionFamily::Demo: score = 100; break;
                case EditionFamily::Prerelease: score = 50; break;
                default: score = 10; break;
                }
                if (wanted && profile->family == wanted->family) score += 50;
                if (wanted && profile->language == wanted->language) score += 20;
                if (profile->verified_gameplay) score += 5;
            } else {
                score = 1;
            }
            if (score > best) {
                best = score;
                base = &e;
            }
        }
        p.id = d.id;
        if (base == nullptr) {
            p.report.notes.push_back("needs a SkyRoads game in the library");
        } else {
            p.base_entry_id = base->id;
            p.provider = base->provider;
            p.report = base->report;
            p.report.notes.clear();
            if (best < 5000) {
                // Two releases of one title are told apart by what kind each is.
                std::string made = wanted ? wanted->title : std::string("another version");
                std::string with = base->title;
                if (wanted && wanted->title == base->title) {
                    made += " (" + wanted->edition + ")";
                    with += " (" + base->subtitle + ")";
                }
                p.base_note = "Made for " + made + "; playing with your " + with;
            }
        }
        describe(p);
        entries_.push_back(std::move(p));
    }
    pending_packs_.clear();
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
        if (!e.pack && e.report.profile && e.report.profile->id == key && e.report.playable()) return &e;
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
    // The first 16 characters of the id, when they can be a folder name
    // (content ids are hex digits, as are the pack ids we make); any other
    // id by its hash.
    bool plain = !entry.id.empty();
    for (const char c : entry.id) {
        plain = plain && ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
                          c == '-');
    }
    std::string key = entry.id.substr(0, 16);
    if (!plain) {
        Sha256 hash;
        hash.update(entry.id);
        key = hash.finish_hex().substr(0, 16);
    }
    const auto dir = root_ / (entry.pack ? "pack-data" : "installations") / key;
    Json j = Json::object();
    j["format"] = "skyroads-installation-info/1";
    j["written_by"] = written_by();
    j["id"] = entry.id;
    j["title"] = entry.title;
    j["subtitle"] = entry.subtitle;
    j["last_source"] = entry.source_label();
    const std::string text = j.dump() + '\n';
    std::string& written = info_written_[dir];
    if (written == text) return dir;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    try {
        const auto current = read_file_if_exists(dir / "info.json");
        if (!current || std::string(current->begin(), current->end()) != text) {
            write_file_atomic(dir / "info.json", text);
        }
        written = text;
    } catch (const std::exception&) {
        // Informational only: the folder is usable without it.
    }
    return dir;
}

} // namespace skyroads
