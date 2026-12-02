// The replay player's control bar: what is playing, play/pause, time, speed,
// a seek bar and the keys. Pure model drawn into a UiCanvas; the shell
// supplies input and state.
#pragma once

#include <string>

#include "ui_canvas.hpp"

namespace skyroads {

struct ReplayBarState {
    std::string title;        // e.g. "Road 7"
    double seconds = 0.0;     // position
    double length = 0.0;      // seconds
    bool paused = false;
    bool ended = false;
    std::string speed;        // "1x"
    std::string outcome;      // shown at the end: "Finished 0:42.31" / "Crashed"
};

struct ReplayBarHit {
    enum class Kind { None, PlayPause, Seek, Slower, Faster, Close } kind = Kind::None;
    double fraction = 0.0;    // Seek: 0..1 along the bar
};

class ReplayBar {
public:
    // Text scale for a window of this height: in proportion to it, like the
    // other panels over a road.
    static int scale_for(int window_height);
    // The bar's size at a text scale; the width fits its widest row.
    static int height_for(int scale);
    static int min_width(int scale);
    void draw(UiCanvas& canvas, UiRect area, const ReplayBarState& state, int scale);
    // Pointer position in the bar's canvas pixels.
    ReplayBarHit hit(float x, float y) const;

private:
    UiRect play_{}, seek_{}, slower_{}, faster_{}, close_{};
};

} // namespace skyroads
