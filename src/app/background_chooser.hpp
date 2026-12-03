// Choosing a map's background as pictures, the same in the launcher and the
// editor: the base game's worlds, your own picture, or the worlds of another
// installed game (Back steps up a level).
//
// Picture keys (see PictureSource): "world:<edition>:<0..9>" for a world,
// and the caller's own key for the map's own picture.
#pragma once

#include <string>
#include <vector>

#include "picture_grid.hpp"

namespace skyroads {

struct BackgroundGame {
    std::string edition;  // edition profile id
    std::string title;    // shown under its picture
};

struct BackgroundChoice {
    enum class Kind { None, Closed, World, OwnPicture } kind = Kind::None;
    int world = 0;
    std::string edition;  // World: the game it comes from ("" = the base game)
};

class BackgroundChooser {
public:
    // `current_edition` is "" for the base game; `own_key` is the picture
    // key of the map's own picture when it has one.
    void open(const std::string& map_name, const std::string& base_edition, std::vector<BackgroundGame> others,
              int current_world, const std::string& current_edition, bool own_picture,
              const std::string& own_key);
    bool active() const { return level_ != Level::Closed; }
    void set_touch(bool touch, int target) { grid_.set_touch(touch, target); }
    void close() { level_ = Level::Closed; }

    BackgroundChoice handle(const GridInput& input);
    void draw(UiCanvas& canvas, UiRect area, double time_seconds, const PictureSource& pictures) {
        if (active()) grid_.draw(canvas, area, time_seconds, pictures);
    }

private:
    enum class Level { Closed, Base, Games, Worlds };
    void show_base();
    void show_games();
    void show_worlds(std::size_t game);

    PictureGrid grid_;
    Level level_ = Level::Closed;
    std::string map_name_;
    std::string base_;
    std::vector<BackgroundGame> others_;
    int world_ = 0;
    std::string edition_;
    bool own_ = false;
    std::string own_key_;
    std::size_t game_ = 0;
};

} // namespace skyroads
