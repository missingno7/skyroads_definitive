// The replay player's control bar: play/pause, time, speed and a seek bar.
// Pure model drawn into a UiCanvas; the shell supplies input and state.
#pragma once

#include <string>

#include "ui_canvas.hpp"

namespace skyroads {

struct ReplayBarState {
    std::string title;        // e.g. "Road 7  Best run"
    double seconds = 0.0;     // position
    double length = 0.0;      // seconds
    bool paused = false;
    bool ended = false;
    std::string speed;        // "1x"
    std::string outcome;      // shown at the end: "Finished" / "Crashed"
};

struct ReplayBarHit {
    enum class Kind { None, PlayPause, Seek, Slower, Faster, Close } kind = Kind::None;
    double fraction = 0.0;    // Seek: 0..1 along the bar
};

class ReplayBar {
public:
    // Bar height for a given width.
    static int height_for(int width);
    void draw(UiCanvas& canvas, UiRect area, const ReplayBarState& state);
    // Pointer position in the bar's canvas pixels.
    ReplayBarHit hit(float x, float y) const;

private:
    UiRect play_{}, seek_{}, slower_{}, faster_{}, close_{};
};

} // namespace skyroads
