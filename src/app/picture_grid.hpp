// A grid of pictures to choose from (map backgrounds): used by the launcher
// and the editor alike. Pure model drawn into a UiCanvas; pictures are
// fetched by key from the shell when drawn, so only visible ones load.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ui_canvas.hpp"

namespace skyroads {

struct PictureRef {
    const std::vector<std::uint8_t>* rgba = nullptr;  // null: none (yet)
    int width = 0;
    int height = 0;
};
// Supplies a picture for a key such as "world:classic-en:3"; may return none.
using PictureSource = std::function<PictureRef(const std::string& key)>;

struct PictureTile {
    std::string label;
    std::string picture;  // key for the PictureSource; empty: a plain tile
    bool current = false; // marked as the one in use
};

struct GridInput {
    enum class Kind { Up, Down, Left, Right, Confirm, Back, Motion, Click, Wheel } kind;
    float x = 0, y = 0;  // canvas pixels (Wheel: y = notches)
};

struct GridResult {
    int chosen = -1;    // index of the chosen tile
    bool back = false;  // closed without choosing
};

class PictureGrid {
public:
    void set_title(std::string title) { title_ = std::move(title); }
    void set_message(std::string message) { message_ = std::move(message); }
    void set_tiles(std::vector<PictureTile> tiles);
    void set_cursor(std::size_t index);

    GridResult handle(const GridInput& input);
    // Draws a panel inside `area` (dimming everything around it).
    void draw(UiCanvas& canvas, UiRect area, double time_seconds, const PictureSource& pictures);

private:
    std::string title_;
    std::string message_;
    std::vector<PictureTile> tiles_;
    std::size_t cursor_ = 0;
    int hover_ = -1;
    int columns_ = 4;
    int scroll_ = 0;  // first visible row
    int rows_visible_ = 1;
    std::vector<UiRect> rects_;
    UiRect frame_{};
    UiRect close_{};
};

} // namespace skyroads
