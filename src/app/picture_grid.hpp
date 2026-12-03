// A grid of pictures to choose from (map backgrounds): used by the launcher
// and the editor alike. Pure model drawn into a UiCanvas; pictures are
// fetched by key from the shell when drawn, so only visible ones load.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "ui_canvas.hpp"

namespace skyroads {

struct PictureRef {
    const std::vector<std::uint8_t>* rgba = nullptr;  // null: none (yet)
    int width = 0;
    int height = 0;
};
// Which picture: a world of an installed game, or a pack map's own picture.
struct PictureKey {
    enum class Kind { World, OwnPicture };
    Kind kind = Kind::World;
    std::string edition;  // World: the game's edition profile id
    int world = 0;        // World: 0..9
    std::string pack;     // OwnPicture: the pack's id
    std::string map;      // OwnPicture: the map's id

    static PictureKey of_world(std::string edition, int world) {
        PictureKey key;
        key.edition = std::move(edition);
        key.world = world;
        return key;
    }
    static PictureKey of_map(std::string pack, std::string map) {
        PictureKey key;
        key.kind = Kind::OwnPicture;
        key.pack = std::move(pack);
        key.map = std::move(map);
        return key;
    }

    // (So that the shell can keep what it made, by key.)
    friend bool operator==(const PictureKey& a, const PictureKey& b) {
        return std::tie(a.kind, a.edition, a.world, a.pack, a.map) ==
               std::tie(b.kind, b.edition, b.world, b.pack, b.map);
    }
    friend bool operator<(const PictureKey& a, const PictureKey& b) {
        return std::tie(a.kind, a.edition, a.world, a.pack, a.map) <
               std::tie(b.kind, b.edition, b.world, b.pack, b.map);
    }
};
// Supplies the picture of a key; may return none.
using PictureSource = std::function<PictureRef(const PictureKey& key)>;

struct PictureTile {
    std::string label;
    std::optional<PictureKey> picture;  // for the PictureSource; none: a plain tile
    bool current = false;               // marked as the one in use
};

struct GridInput {
    enum class Kind { Up, Down, Left, Right, Confirm, Back, Motion, Click, Wheel, Scroll } kind;
    // Canvas pixels. Wheel: y = notches. Scroll: y = how far a finger moved
    // the content (canvas pixels, down positive).
    float x = 0, y = 0;
};

struct GridResult {
    int chosen = -1;    // index of the chosen tile
    bool back = false;  // closed without choosing
};

class PictureGrid {
public:
    void set_title(std::string title) { title_ = std::move(title); }
    void set_tiles(std::vector<PictureTile> tiles);
    void set_cursor(std::size_t index);
    // Touch: a finger-sized close button. `target` in canvas pixels.
    void set_touch(bool touch, int target) {
        touch_ = touch;
        touch_target_ = target;
    }

    GridResult handle(const GridInput& input);
    // Draws a panel inside `area` (dimming everything around it).
    void draw(UiCanvas& canvas, UiRect area, double time_seconds, const PictureSource& pictures);

private:
    std::string title_;
    std::vector<PictureTile> tiles_;
    std::size_t cursor_ = 0;
    int hover_ = -1;
    int columns_ = 4;
    int scroll_ = 0;  // first visible row
    // Keys move the cursor and the view follows it; the wheel or a finger
    // move only the view.
    bool follow_cursor_ = true;
    float scroll_rest_ = 0;  // a finger's scroll not yet a whole row (pixels)
    int row_step_ = 1;       // a row of tiles with its gap (pixels)
    int rows_visible_ = 1;
    bool touch_ = false;
    int touch_target_ = 0;
    std::vector<UiRect> rects_;
    UiRect frame_{};
    UiRect close_{};
};

} // namespace skyroads
