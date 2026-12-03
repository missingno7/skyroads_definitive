#include "background_chooser.hpp"

namespace skyroads {

namespace {
// The first level's tiles, in order: the base game's worlds, the map's own
// picture, and (with another game installed) the way to its worlds.
constexpr int kWorldTiles = 10;
constexpr int kPictureTile = kWorldTiles;
constexpr int kOtherGamesTile = kPictureTile + 1;
} // namespace

void BackgroundChooser::open(const std::string& map_name, const std::string& base_edition,
                             std::vector<BackgroundGame> others, int current_world,
                             const std::string& current_edition, bool own_picture, const PictureKey& own_key) {
    map_name_ = map_name;
    base_ = base_edition;
    others_ = std::move(others);
    world_ = current_world;
    edition_ = current_edition == base_edition ? std::string() : current_edition;
    own_ = own_picture;
    own_key_ = own_key;
    show_base();
}

void BackgroundChooser::show_base() {
    level_ = Level::Base;
    std::vector<PictureTile> tiles;
    for (int w = 0; w < kWorldTiles; ++w) {
        tiles.push_back({"World " + std::to_string(w + 1), PictureKey::of_world(base_, w),
                         !own_ && edition_.empty() && w == world_});
    }
    // A tile's name has 13 characters, 11 once it is marked current. The
    // map's own picture: the tile always asks for a file.
    tiles.push_back({"Picture...", own_ ? std::optional<PictureKey>(own_key_) : std::nullopt, own_});
    if (!others_.empty()) {
        tiles.push_back({"Other game...", PictureKey::of_world(others_.front().edition, 0), false});
    }
    grid_.set_title("Background of " + map_name_);
    grid_.set_tiles(std::move(tiles));
}

void BackgroundChooser::show_games() {
    level_ = Level::Games;
    std::vector<PictureTile> tiles;
    for (const auto& g : others_) {
        tiles.push_back({g.title, PictureKey::of_world(g.edition, 0), !own_ && g.edition == edition_});
    }
    grid_.set_title("Worlds from another game");
    grid_.set_tiles(std::move(tiles));
}

void BackgroundChooser::show_worlds(std::size_t game) {
    level_ = Level::Worlds;
    game_ = game;
    const BackgroundGame& g = others_[game];
    std::vector<PictureTile> tiles;
    for (int w = 0; w < kWorldTiles; ++w) {
        tiles.push_back({"World " + std::to_string(w + 1), PictureKey::of_world(g.edition, w),
                         !own_ && g.edition == edition_ && w == world_});
    }
    grid_.set_title(g.title);
    grid_.set_tiles(std::move(tiles));
}

BackgroundChoice BackgroundChooser::handle(const GridInput& input) {
    BackgroundChoice choice;
    if (!active()) return choice;
    const GridResult r = grid_.handle(input);
    if (r.back) {
        // Back steps up a level; from the first one it closes.
        if (level_ == Level::Worlds) {
            show_games();
            grid_.set_cursor(game_);
        } else if (level_ == Level::Games) {
            show_base();
            grid_.set_cursor(kOtherGamesTile);
        } else {
            close();
            choice.kind = BackgroundChoice::Kind::Closed;
        }
        return choice;
    }
    if (r.chosen < 0) return choice;
    const int i = r.chosen;
    switch (level_) {
    case Level::Base:
        if (i < kWorldTiles) {
            choice = {BackgroundChoice::Kind::World, i, {}};
            close();
        } else if (i == kPictureTile) {
            choice.kind = BackgroundChoice::Kind::OwnPicture;
            close();
        } else {
            show_games();
        }
        break;
    case Level::Games: show_worlds(std::size_t(i)); break;
    case Level::Worlds:
        choice = {BackgroundChoice::Kind::World, i, others_[game_].edition};
        close();
        break;
    case Level::Closed: break;
    }
    return choice;
}

} // namespace skyroads
