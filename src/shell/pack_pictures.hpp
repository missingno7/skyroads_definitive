// Pack map backgrounds: the world picture a map's look stands for, the art
// a map is drawn with, a map's own picture from a PNG, and the pictures
// the background chooser shows.
#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "picture_archive.hpp"
#include "picture_grid.hpp"
#include "png.hpp"

namespace skyroads {
class GameLibrary;
class GameplayVisualAssets;
class Pack;
class ProductResources;
struct LibraryEntry;
struct PackMap;
}

namespace shell {

// Turns a pack map's look into the world picture it is drawn with: its own
// picture (reduced to an original-style 113-colour world) or a world of
// another installed game. Results are cached; the base game's own worlds
// need nothing.
class LookResolver {
public:
    explicit LookResolver(const skyroads::GameLibrary& library);
    ~LookResolver();

    // A map's background in words: "Own picture", "World 3", or "World 3
    // of <game>" for a world of another game than the pack's base.
    std::string label(const skyroads::Pack& pack, const skyroads::PackMap& map) const;

    // A sentence for a map whose world is a stand-in; empty otherwise.
    std::string note(const skyroads::Pack& pack, const skyroads::PackMap& map) const;

    // nullopt: the map uses one of the base game's own worlds.
    std::optional<skyroads::PictureArchive> picture(const skyroads::Pack& pack, const skyroads::PackMap& map);

    // The art a map is drawn with: the base art, with the map's world
    // replaced when its look needs it (null: the base art as it is).
    std::shared_ptr<const skyroads::GameplayVisualAssets> visuals(const skyroads::GameplayVisualAssets& base,
                                                                  const skyroads::Pack& pack,
                                                                  const skyroads::PackMap& map);

    // Every map's picture, by map id (for a game session).
    std::map<std::string, skyroads::PictureArchive> pictures(const skyroads::Pack& pack);

private:
    // Where a map's world picture comes from: a world slot of an installed
    // game. The world it was made with (a slot of the pack's base edition,
    // or of `look.game`) is found by its picture in whichever installed game
    // has it (editions put the same pictures in other slots, and any of
    // them will do); without one, a stand-in: the base game's own world.
    struct WorldSource {
        const skyroads::LibraryEntry* game = nullptr;  // null: no base game
        std::size_t slot = 0;
        bool stand_in = false;
        std::string wanted;  // a stand-in: the edition that has the real one
    };

    WorldSource world_source(const skyroads::Pack& pack, const skyroads::PackMap& map) const;
    std::string game_title(const std::string& edition) const;

    const skyroads::GameLibrary& library_;
    std::map<std::string, skyroads::PictureArchive> pictures_;
    std::map<std::string, std::unique_ptr<skyroads::ProductResources>> games_;
};

// Gives the map `map_id` of `pack` the PNG file `png` as its own background
// picture (the pack is changed in memory; saving it is the caller's).
// Throws when the file cannot be read or does not work as a background.
// Returns the map's index, or nothing when the pack has no such map.
std::optional<std::size_t> import_map_picture(skyroads::Pack& pack, const std::string& map_id,
                                              const std::filesystem::path& png);

// The pictures the background chooser shows, by key: "world:<edition>:<w>"
// for a world of an installed game, "own:<pack id>:<map id>" for a map's own
// picture (as it will look: reduced to an original-style world). Cached.
class BackgroundPictures {
public:
    explicit BackgroundPictures(const skyroads::GameLibrary& library);
    ~BackgroundPictures();

    // A pack whose pictures are looked up first (the editor's, which may be
    // newer than the library's copy).
    void set_pack(const skyroads::Pack* pack) { pack_ = pack; }
    void forget(const std::string& key) { cache_.erase(key); }

    skyroads::PictureRef get(const std::string& key);

    // A world picture as an image (its transparent colour black).
    static skyroads::RgbaImage to_rgba(const skyroads::PictureArchive& world);

private:
    skyroads::RgbaImage make(const std::string& key);

    const skyroads::GameLibrary& library_;
    const skyroads::Pack* pack_ = nullptr;
    std::map<std::string, skyroads::RgbaImage> cache_;
    std::map<std::string, std::unique_ptr<skyroads::ProductResources>> games_;
};

} // namespace shell
