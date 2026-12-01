#include "background_chooser.hpp"

namespace skyroads {

namespace {
std::string world_key(const std::string& edition, int world) {
    return "world:" + edition + ":" + std::to_string(world);
}
} // namespace

void BackgroundChooser::open(const std::string& map_name, const std::string& base_edition,
                             std::vector<BackgroundGame> others, int current_world,
                             const std::string& current_edition, bool own_picture, const std::string& own_key) {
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
    for (int w = 0; w < 10; ++w) {
        tiles.push_back({"World " + std::to_string(w + 1), world_key(base_, w),
                         !own_ && edition_.empty() && w == world_});
    }
    tiles.push_back({own_ ? "Picture" : "Picture...", own_ ? own_key_ : std::string(), own_});
    if (!others_.empty()) tiles.push_back({"Other games...", world_key(others_.front().edition, 0), false});
    grid_.set_title("Background of " + map_name_);
    grid_.set_message(own_ ? "Choose Picture again to pick a different file." : std::string());
    grid_.set_tiles(std::move(tiles));
}

void BackgroundChooser::show_games() {
    level_ = Level::Games;
    std::vector<PictureTile> tiles;
    for (const auto& g : others_) tiles.push_back({g.title, world_key(g.edition, 0), !own_ && g.edition == edition_});
    grid_.set_title("Worlds from another game");
    grid_.set_message({});
    grid_.set_tiles(std::move(tiles));
}

void BackgroundChooser::show_worlds(std::size_t game) {
    level_ = Level::Worlds;
    game_ = game;
    const BackgroundGame& g = others_[game];
    std::vector<PictureTile> tiles;
    for (int w = 0; w < 10; ++w) {
        tiles.push_back({"World " + std::to_string(w + 1), world_key(g.edition, w),
                         !own_ && g.edition == edition_ && w == world_});
    }
    grid_.set_title(g.title);
    grid_.set_message({});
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
            grid_.set_cursor(11);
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
        if (i < 10) {
            choice = {BackgroundChoice::Kind::World, i, {}};
            close();
        } else if (i == 10) {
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
