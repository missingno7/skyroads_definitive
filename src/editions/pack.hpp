// Map packs: a user's own collection of maps (docs/design/PACKS.md).
//
// A pack has details (name, author, description, title image) and an
// ordered list of maps of any length. Each map has a name, a road and a
// look (the background of an original world, or a picture of its own).
// Shared art and sounds come from the pack's base game.
//
// A package is a folder (while you work on it) or a ZIP (to share), with a
// flat file namespace:
//
//   PACK.JSON   format skyroads-pack/1: details, base game, maps in order
//   TITLE.PNG   optional title image
//   M0001.RO    one editor-format road per map, named by the map's id
//   *.PNG       optional custom backgrounds
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "asset_provider.hpp"
#include "json.hpp"
#include "road_format.hpp"

namespace skyroads {

inline constexpr const char* kPackManifestName = "PACK.JSON";
inline constexpr const char* kPackFormat = "skyroads-pack/1";
inline constexpr const char* kPackFormatName = "skyroads-pack";
inline constexpr int kPackFormatVersion = 1;
// Features a pack may require ("requires" in PACK.JSON): a reader refuses a
// pack that requires one it does not know, rather than play it wrongly.
//   definitive-limits  maps beyond the original game's limits
inline constexpr const char* kPackFeatures[] = {"definitive-limits"};
inline constexpr const char* kPackTitleImage = "TITLE.PNG";
inline constexpr int kPackWorlds = 10;

// How a map looks: the background (and road palette context) of one of
// the original worlds, or a picture of its own.
struct PackLook {
    int world = 0;        // 0..9: the original world whose picture is used
    std::string game;     // edition profile id of that world's game; empty = the pack's base
    std::string image;    // custom background file in the pack; empty = the world's picture

    bool operator==(const PackLook& o) const {
        return world == o.world && game == o.game && image == o.image;
    }
};

struct PackMap {
    std::string id;       // stable key for stats and runs, e.g. "M0007"
    std::string name;
    std::string section;  // heading shown before this map; empty = none
    PackLook look;
    bool definitive_only = false;  // may exceed the original game's limits
    RoadDocument road;
    // The road's file; empty = "<id>.RO". Only the .RO format is known today:
    // another road format would be a later version's (a reader refuses it).
    std::string road_file;
    Json raw;  // the map's entry as loaded, so unknown keys survive a save

    std::string file() const { return road_file.empty() ? id + ".RO" : road_file; }
};

struct PackDetails {
    std::string id;       // stable identity: keys this pack's stats and runs
    std::string name;
    std::string author;
    std::string description;
    std::string version = "1.0";
    std::string base_edition = "classic-en";  // EditionProfile id for shared art and sounds
    std::string base_content_id;              // optional exact base data set
};

class Pack {
public:
    PackDetails details;
    std::vector<PackMap> maps;
    // Other files of the package by name: TITLE.PNG and custom backgrounds.
    std::map<std::string, std::vector<std::uint8_t>> files;
    Json raw;  // the loaded manifest, so unknown keys survive a save

    // A new, empty pack with a fresh id.
    static Pack create(const std::string& name);

    // Whether a mounted package is a pack.
    static bool is_package(const AssetProvider& provider);
    // Reads a package; throws with a short message on errors.
    static Pack read(const AssetProvider& provider);
    // Reads a folder or a .zip.
    static Pack load(const std::filesystem::path& package);

    // Map list editing. New maps get the next free id.
    std::size_t add_map(RoadDocument road, std::string name, PackLook look,
                        std::size_t at = std::size_t(-1));
    bool remove_map(std::size_t index);  // its own picture goes too, unless another map uses it
    // A map's own background picture. Maps may share one (a duplicated map
    // keeps its original's): a new picture is stored under a name no other
    // map uses, and a picture is dropped only when no map uses it any more.
    void set_map_picture(std::size_t index, std::vector<std::uint8_t> png);
    void clear_map_picture(std::size_t index);  // back to a world
    bool move_map(std::size_t from, std::size_t to);
    std::size_t duplicate_map(std::size_t index);
    std::string next_map_id() const;
    const PackMap* find_map(const std::string& id) const;

    const std::vector<std::uint8_t>* title_image() const;

    // Errors (cannot save or play) and warnings (things to know).
    std::vector<RoadIssue> validate() const;

    std::string manifest_json() const;
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> package_files() const;

    // Writes the whole pack into a folder: roads and pictures first, the
    // manifest last (a save cut short leaves the pack as it was saved
    // before), then removes the roads and pictures that left the pack.
    // Only files the folder's previous manifest named are removed; any
    // other file in the folder is left alone. Refuses game distributions
    // and a folder holding a pack of a newer format version.
    void save(const std::filesystem::path& folder) const;
    // Writes one map's road and the manifest (the editor's Save).
    void save_map(const std::filesystem::path& folder, std::size_t index) const;
    // Writes the pack as a ZIP to share.
    void export_zip(const std::filesystem::path& zip) const;

    // Whether the original DOS game could load these maps as its 30 roads
    // (at most 30 maps, within its limits, archive under 64 KiB), and the
    // ROADS.LZS that does it, packed over `base_archive`.
    std::vector<std::string> dos_export_problems(const std::vector<std::uint8_t>& base_archive) const;
    std::vector<std::uint8_t> dos_roads_archive(const std::vector<std::uint8_t>& base_archive) const;
};

// A fresh random pack id (16 hex digits).
std::string new_pack_id();

// A folder name for a pack in `root` that is not taken yet.
std::filesystem::path unused_pack_folder(const std::filesystem::path& root, const std::string& name);

} // namespace skyroads
