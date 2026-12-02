// A small titled menu panel: the pause menu and the end-of-road results.
// Pure model drawn into a UiCanvas; the shell supplies input.
#pragma once

#include <algorithm>
#include <string>
#include <vector>

#include "library_view.hpp"
#include "ui_canvas.hpp"

namespace skyroads {

struct MenuLine {
    std::string label;
    std::string value;   // right-aligned (e.g. a time); may be empty
    Rgba colour{0xf2, 0xf2, 0xff, 255};
};

struct MenuResult {
    int chosen = -1;     // index into actions
    bool back = false;   // Esc / Back
};

class MenuView {
public:
    void set_title(std::string title) { title_ = std::move(title); }
    void set_subtitle(std::string subtitle) { subtitle_ = std::move(subtitle); }
    void set_highlight(std::string text) { highlight_ = std::move(text); }
    void set_lines(std::vector<MenuLine> lines) { lines_ = std::move(lines); }
    void set_actions(std::vector<std::string> actions);
    void set_cursor(std::size_t index) { cursor_ = index < actions_.size() ? index : 0; }

    MenuResult handle(const LauncherInput& input);
    void draw(UiCanvas& canvas, UiRect area, double time_seconds);

    // Natural height for the content at a given text scale and width.
    int preferred_height(int scale, int width) const;
    // Touch mode and the 48 dp touch target (pixels): rows at least that tall.
    void set_touch(bool touch, int target) {
        touch_ = touch;
        touch_target_ = target;
    }

private:
    int row_height(int s) const { return std::max(14 * s, touch_ ? touch_target_ : 0); }
    bool touch_ = false;
    int touch_target_ = 0;
    int action_at(float x, float y) const;

    std::string title_;
    std::string subtitle_;
    std::string highlight_;
    std::vector<MenuLine> lines_;
    std::vector<std::string> actions_;
    std::size_t cursor_ = 0;
    int hover_ = -1;
    std::vector<UiRect> rows_;
};

} // namespace skyroads
