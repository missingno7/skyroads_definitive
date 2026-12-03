// Pack map backgrounds: looks and the chooser's pictures.
#pragma once

#include "launch.hpp"

namespace shell {

// Turns a pack map's look into the world picture it is drawn with: its own
// picture (reduced to an original-style 113-colour world) or a world of
// another installed game. Results are cached; the base game's own worlds
// need nothing.
class LookResolver {
public:
    explicit LookResolver(const skyroads::GameLibrary& library) : library_(library) {}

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

    WorldSource world_source(const skyroads::Pack& pack, const skyroads::PackMap& map) const {
        const skyroads::PackLook& look = map.look;
        const int world = std::clamp(look.world, 0, skyroads::kPackWorlds - 1);
        const std::string edition = look.game.empty() ? pack.details.base_edition : look.game;
        const skyroads::LibraryEntry* pack_entry = library_.find(pack.details.id);
        const skyroads::LibraryEntry* base =
            pack_entry && !pack_entry->base_entry_id.empty() ? library_.find(pack_entry->base_entry_id) : nullptr;
        const auto profile_of = [](const skyroads::LibraryEntry* e) {
            return e && e->report.profile ? e->report.profile->id : std::string();
        };
        const auto has_world = [](const skyroads::LibraryEntry* e, int slot) {
            return e && e->provider && e->provider->exists("WORLD" + std::to_string(slot) + ".LZS");
        };
        WorldSource out;
        out.game = base;
        out.slot = std::size_t(world);
        if (base == nullptr) return out;
        // The edition itself.
        std::vector<const skyroads::LibraryEntry*> games{base};
        for (const auto& e : library_.entries()) {
            if (!e.pack && e.report.playable() && &e != base) games.push_back(&e);
        }
        for (const auto* g : games) {
            if (profile_of(g) == edition && has_world(g, world)) {
                out.game = g;
                return out;
            }
        }
        // Its picture, in any installed game.
        const std::string picture = skyroads::world_picture(edition, world);
        if (!picture.empty()) {
            for (const auto* g : games) {
                for (int slot = 0; slot < skyroads::kPackWorlds; ++slot) {
                    if (skyroads::world_picture(profile_of(g), slot) == picture && has_world(g, slot)) {
                        out.game = g;
                        out.slot = std::size_t(slot);
                        return out;
                    }
                }
            }
        }
        // A stand-in: the base game's world of that number (or its first).
        out.stand_in = true;
        if (!has_world(base, world)) out.slot = 0;
        const skyroads::EditionProfile* p = skyroads::find_edition_profile(edition);
        out.wanted = p ? p->title + " (" + p->edition + ")" : edition;
        return out;
    }

    // A map's background in words: "Own picture", "World 3", or "World 3
    // of <game>" for a world of another game than the pack's base.
    std::string label(const skyroads::Pack& pack, const skyroads::PackMap& map) const {
        const skyroads::PackLook& look = map.look;
        if (!look.image.empty()) return "Own picture";
        std::string label = "World " + std::to_string(look.world + 1);
        if (!look.game.empty() && look.game != pack.details.base_edition) label += " of " + game_title(look.game);
        return label;
    }

    // A sentence for a map whose world is a stand-in; empty otherwise.
    std::string note(const skyroads::Pack& pack, const skyroads::PackMap& map) const {
        if (!map.look.image.empty()) return {};
        const WorldSource source = world_source(pack, map);
        if (!source.stand_in || source.game == nullptr) return {};
        return "Its background is in " + source.wanted + ", which isn't in your library: shown with a stand-in.";
    }

    // nullopt: the map uses one of the base game's own worlds.
    std::optional<skyroads::PictureArchive> picture(const skyroads::Pack& pack, const skyroads::PackMap& map) {
        const skyroads::PackLook& look = map.look;
        const std::size_t world = std::size_t(std::clamp(look.world, 0, skyroads::kPackWorlds - 1));
        if (!look.image.empty()) {
            const auto file = pack.files.find(look.image);
            if (file == pack.files.end()) return std::nullopt;
            const std::string key = pack.details.id + "/" + look.image + "/" +
                                    std::to_string(file->second.size()) + "/" +
                                    std::to_string(skyroads::crc32(file->second));
            auto it = pictures_.find(key);
            if (it == pictures_.end()) {
                it = pictures_.emplace(key, skyroads::world_from_image(skyroads::decode_png(file->second))).first;
            }
            return it->second;
        }
        const WorldSource source = world_source(pack, map);
        const skyroads::LibraryEntry* pack_entry = library_.find(pack.details.id);
        const std::string base_id = pack_entry ? pack_entry->base_entry_id : std::string();
        if (source.game == nullptr || (source.game->id == base_id && source.slot == world)) return std::nullopt;
        auto& res = games_[source.game->id];
        if (!res) {
            res = std::make_unique<skyroads::ProductResources>(
                skyroads::ProductResources::load(*source.game->provider));
        }
        return res->visuals().world(source.slot);
    }

    // The art a map is drawn with: the base art, with the map's world
    // replaced when its look needs it (null: the base art as it is).
    std::shared_ptr<const skyroads::GameplayVisualAssets> visuals(const skyroads::GameplayVisualAssets& base,
                                                                  const skyroads::Pack& pack,
                                                                  const skyroads::PackMap& map) {
        auto pic = picture(pack, map);
        if (!pic) return nullptr;
        return std::make_shared<const skyroads::GameplayVisualAssets>(
            base.with_world(std::size_t(std::clamp(map.look.world, 0, skyroads::kPackWorlds - 1)), std::move(*pic)));
    }

    // Every map's picture, by map id (for a game session).
    std::map<std::string, skyroads::PictureArchive> pictures(const skyroads::Pack& pack) {
        std::map<std::string, skyroads::PictureArchive> out;
        for (const auto& m : pack.maps) {
            try {
                if (auto p = picture(pack, m)) out.emplace(m.id, std::move(*p));
            } catch (const std::exception& error) {
                SDL_Log("background of %s: %s", m.name.c_str(), error.what());
            }
        }
        return out;
    }

private:
    std::string game_title(const std::string& edition) const {
        for (const auto& e : library_.entries()) {
            if (!e.pack && e.report.profile && e.report.profile->id == edition) {
                return e.subtitle;  // "Xmas Special, English, 1993"
            }
        }
        return edition;
    }

    const skyroads::GameLibrary& library_;
    std::map<std::string, skyroads::PictureArchive> pictures_;
    std::map<std::string, std::unique_ptr<skyroads::ProductResources>> games_;
};

// Gives the map `map_id` of `pack` the PNG file `png` as its own background
// picture (the pack is changed in memory; saving it is the caller's).
// Throws when the file cannot be read or does not work as a background.
// Returns the map's index, or nothing when the pack has no such map.
std::optional<std::size_t> import_map_picture(skyroads::Pack& pack, const std::string& map_id,
                                              const std::filesystem::path& png) {
    std::vector<std::uint8_t> bytes = skyroads::read_file(png);
    (void)skyroads::world_from_image(skyroads::decode_png(bytes));  // must work as a background
    for (std::size_t k = 0; k < pack.maps.size(); ++k) {
        if (pack.maps[k].id != map_id) continue;
        pack.set_map_picture(k, std::move(bytes));
        return k;
    }
    return std::nullopt;
}

// The pictures the background chooser shows, by key: "world:<edition>:<w>"
// for a world of an installed game, "own:<pack id>:<map id>" for a map's own
// picture (as it will look: reduced to an original-style world). Cached.
class BackgroundPictures {
public:
    explicit BackgroundPictures(const skyroads::GameLibrary& library) : library_(library) {}

    // A pack whose pictures are looked up first (the editor's, which may be
    // newer than the library's copy).
    void set_pack(const skyroads::Pack* pack) { pack_ = pack; }
    void forget(const std::string& key) { cache_.erase(key); }

    skyroads::PictureRef get(const std::string& key) {
        auto it = cache_.find(key);
        if (it == cache_.end()) {
            skyroads::RgbaImage image;
            try {
                image = make(key);
            } catch (const std::exception& error) {
                SDL_Log("picture %s: %s", key.c_str(), error.what());
            }
            it = cache_.emplace(key, std::move(image)).first;
        }
        if (it->second.pixels.empty()) return {};
        return {&it->second.pixels, it->second.width, it->second.height};
    }

    static skyroads::RgbaImage to_rgba(const skyroads::PictureArchive& world) {
        skyroads::RgbaImage out;
        const auto& pic = world.pictures.front();
        out.width = pic.line_length;
        out.height = pic.lines;
        out.pixels.resize(std::size_t(out.width) * std::size_t(out.height) * 4);
        for (std::size_t i = 0; i < pic.pixels.size(); ++i) {
            const std::uint8_t local = pic.pixels[i];
            const auto c = local < world.palette.size() ? world.palette[local] : skyroads::PicturePaletteColor{};
            std::uint8_t* o = &out.pixels[i * 4];
            o[0] = std::uint8_t(local ? c.red * 255 / 63 : 0);
            o[1] = std::uint8_t(local ? c.green * 255 / 63 : 0);
            o[2] = std::uint8_t(local ? c.blue * 255 / 63 : 0);
            o[3] = 255;
        }
        return out;
    }

private:
    skyroads::RgbaImage make(const std::string& key) {
        const auto a = key.find(':');
        const auto b = key.rfind(':');
        if (a == std::string::npos || b == a) return {};
        const std::string kind = key.substr(0, a);
        const std::string first = key.substr(a + 1, b - a - 1);
        const std::string last = key.substr(b + 1);
        if (kind == "world") {
            const int world = std::clamp(std::atoi(last.c_str()), 0, skyroads::kPackWorlds - 1);
            for (const auto& e : library_.entries()) {
                if (e.pack || !e.report.playable() || !e.report.profile || e.report.profile->id != first) continue;
                auto& res = games_[e.id];
                if (!res) {
                    res = std::make_unique<skyroads::ProductResources>(
                        skyroads::ProductResources::load(*e.provider));
                }
                return to_rgba(res->visuals().world(std::size_t(world)));
            }
            return {};
        }
        if (kind == "own") {
            const skyroads::Pack* pack = pack_ && pack_->details.id == first ? pack_ : nullptr;
            if (pack == nullptr) {
                const skyroads::LibraryEntry* e = library_.find(first);
                if (e && e->pack_data) pack = e->pack_data.get();
            }
            const skyroads::PackMap* map = pack ? pack->find_map(last) : nullptr;
            if (map == nullptr || map->look.image.empty()) return {};
            const auto file = pack->files.find(map->look.image);
            if (file == pack->files.end()) return {};
            return to_rgba(skyroads::world_from_image(skyroads::decode_png(file->second)));
        }
        return {};
    }

    const skyroads::GameLibrary& library_;
    const skyroads::Pack* pack_ = nullptr;
    std::map<std::string, skyroads::RgbaImage> cache_;
    std::map<std::string, std::unique_ptr<skyroads::ProductResources>> games_;
};

} // namespace shell
