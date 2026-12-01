// Game library: discovers original distributions and community campaigns
// in library folders (directories and ZIP archives), identifies each one,
// and mounts it as an isolated read-only asset namespace.
#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "asset_provider.hpp"
#include "edition.hpp"
#include "json.hpp"

namespace skyroads {

inline constexpr const char* kCampaignManifestName = "CAMPAIGN.JSON";
inline constexpr const char* kCampaignFormat = "skyroads-campaign/1";

struct CampaignManifest {
    std::string name;
    std::string author;
    std::string description;
    std::string version;
    std::string base_edition;     // EditionProfile id the campaign builds on
    std::string base_content_id;  // optional exact base data set
    std::vector<std::string> road_files;  // optional .RO list (editor format)
    std::string preview;          // optional preview image name in package
    int preview_road = 1;         // road used for a generated thumbnail
    Json raw;

    static CampaignManifest parse(const std::string& text);  // throws
    Json to_json() const;
};

struct LibraryEntry {
    std::string id;               // stable: content id (+ campaign hash)
    std::string title;
    std::string subtitle;         // edition / version / language line
    std::filesystem::path source; // directory or archive
    std::string zip_prefix;       // inside archive, '/'-terminated or empty
    bool campaign = false;
    CampaignManifest manifest;    // when campaign
    std::string base_entry_id;    // when campaign: mounted base
    InstallationReport report;
    std::shared_ptr<const AssetProvider> provider;

    std::string source_label() const;
};

class GameLibrary {
public:
    explicit GameLibrary(std::vector<std::filesystem::path> roots = {});

    void set_roots(std::vector<std::filesystem::path> roots);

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
    void resolve_campaigns();

    std::vector<std::filesystem::path> roots_;
    std::vector<LibraryEntry> entries_;
    std::vector<LibraryEntry> pending_campaigns_;
    std::vector<std::pair<std::shared_ptr<const AssetProvider>, std::filesystem::path>> external_;
};

// Writable per-installation data, kept outside every distribution.
class UserDataStore {
public:
    explicit UserDataStore(std::filesystem::path root);

    const std::filesystem::path& root() const { return root_; }
    // Directory for one installation/campaign, keyed by content identity so
    // moving or renaming the distribution keeps progress. Created on demand.
    std::filesystem::path installation_dir(const LibraryEntry& entry) const;
    std::filesystem::path settings_path() const { return root_ / "settings.json"; }
    std::filesystem::path library_config_path() const { return root_ / "library.json"; }

private:
    std::filesystem::path root_;
};

} // namespace skyroads
