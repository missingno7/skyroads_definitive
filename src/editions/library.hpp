// Game library: discovers original distributions and map packs in library
// folders (directories and ZIP archives) and in the user's own packs
// folder, identifies each one, and mounts it as an isolated read-only
// asset namespace. A pack is played on its base game's art and sounds.
#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "asset_provider.hpp"
#include "edition.hpp"
#include "json.hpp"
#include "pack.hpp"

namespace skyroads {

struct LibraryEntry {
    std::string id;               // stable: content id, or the pack's id
    std::string title;
    std::string subtitle;         // edition / version / language line
    std::filesystem::path source; // directory or archive
    std::string zip_prefix;       // inside archive, '/'-terminated or empty
    bool pack = false;
    std::shared_ptr<const Pack> pack_data;  // when pack
    std::filesystem::path pack_folder;      // one of your packs: its folder (writable)
    std::string base_entry_id;    // when pack: the base game it plays on
    // When pack: the base game it plays on is not the edition it was made
    // with (every release is the same game, so any will do): which, in a
    // sentence. Empty when it is that edition.
    std::string base_note;

    bool own_pack() const { return pack && !pack_folder.empty(); }
    InstallationReport report;
    std::shared_ptr<const AssetProvider> provider;

    std::string source_label() const;
};

class GameLibrary {
public:
    explicit GameLibrary(std::vector<std::filesystem::path> roots = {});

    void set_roots(std::vector<std::filesystem::path> roots);
    // Folder of the user's own packs: each subfolder is an editable pack.
    void set_user_packs_root(std::filesystem::path root) { user_packs_root_ = std::move(root); }
    const std::filesystem::path& user_packs_root() const { return user_packs_root_; }

    // Registers a distribution that is not reachable through the host
    // filesystem (e.g. data packaged inside an Android APK). It is
    // identified on every scan like any discovered directory.
    void add_external(std::shared_ptr<const AssetProvider> provider,
                      std::filesystem::path label);
    const std::vector<std::filesystem::path>& roots() const { return roots_; }

    // Rescans every root. Errors on individual candidates become entries
    // with Compatibility::Incomplete rather than aborting the scan.
    void scan();

    const std::vector<LibraryEntry>& entries() const { return entries_; }

    // Finds by id, id prefix (>= 8 chars), profile id, or source path.
    const LibraryEntry* find(const std::string& key) const;

    // Copies a directory or ZIP into the first root without modifying the
    // source. Returns the destination path.
    std::filesystem::path import(const std::filesystem::path& source);

private:
    void scan_directory(const std::filesystem::path& dir, int depth);
    void scan_archive(const std::filesystem::path& archive);
    void add_candidate(std::shared_ptr<const AssetProvider> provider,
                       const std::filesystem::path& source,
                       const std::string& prefix);
    void resolve_packs();

    std::vector<std::filesystem::path> roots_;
    std::vector<LibraryEntry> entries_;
    std::vector<LibraryEntry> pending_packs_;
    std::filesystem::path user_packs_root_;
    std::vector<std::pair<std::shared_ptr<const AssetProvider>, std::filesystem::path>> external_;
};

// Writable per-installation data, kept outside every distribution.
class UserDataStore {
public:
    explicit UserDataStore(std::filesystem::path root);

    const std::filesystem::path& root() const { return root_; }
    // Directory for one installation or pack, keyed by content identity
    // (a pack by its id) so moving or renaming keeps progress. Created on
    // demand, with an info.json saying whose it is (for a person looking
    // at the folder; nothing reads it).
    std::filesystem::path installation_dir(const LibraryEntry& entry) const;
    std::filesystem::path settings_path() const { return root_ / "settings.json"; }

private:
    std::filesystem::path root_;
    // info.json as last written per directory, so it is written when it
    // changes and not at every call.
    mutable std::map<std::filesystem::path, std::string> info_written_;
};

} // namespace skyroads
