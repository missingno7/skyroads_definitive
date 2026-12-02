#include "replay_bar.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace skyroads {

namespace {
const Rgba kPanel = rgb(0x10122e);
const Rgba kButton = rgb(0x1d2050);
const Rgba kAccent = rgb(0x3fd0ff);
const Rgba kText = rgb(0xf2f2ff);
const Rgba kDim = rgb(0x9ea3d6);
const Rgba kTrack = rgb(0x2a2f74);

// Keys, with the code page 437 arrows \x1b\x1a (left, right) and \x18\x19 (up, down).
const char* const kHints = "Space Play/Pause  \x1b\x1a Seek/Step  \x18\x19 Speed  Esc Back";

std::string clock_text(double seconds) {
    seconds = std::max(0.0, seconds);
    const int hundredths = int(std::floor(seconds * 100.0 + 1e-6));
    char text[32];
    std::snprintf(text, sizeof text, "%d:%02d.%02d", hundredths / 6000, (hundredths / 100) % 60,
                  hundredths % 100);
    return text;
}

bool inside(const UiRect& r, float x, float y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}
} // namespace

int ReplayBar::scale_for(int window_height) { return std::max(1, window_height / 360); }

// Rows (in units of the scale): title and close, controls, seek bar, keys.
int ReplayBar::height_for(int scale) { return 71 * scale; }

int ReplayBar::min_width(int scale) { return UiCanvas::text_width(kHints, scale) + 12 * scale; }

void ReplayBar::draw(UiCanvas& cv, UiRect area, const ReplayBarState& st, int s) {
    const int pad = 6 * s;
    cv.fill(area, kPanel);
    cv.frame(area, rgb(0x3fd0ff, 120), std::max(1, s));
    const int button_h = 14 * s;

    // Row 1: what is playing, [x].
    int y = area.y + pad;
    close_ = {area.x + area.w - pad - 14 * s, y, 14 * s, button_h};
    cv.fill(close_, kButton);
    cv.text(close_.x + 3 * s, close_.y + 3 * s, "x", kText, s);
    cv.text_clipped(area.x + pad, y + 3 * s, st.title, kDim, s, close_.x - 8 * s - area.x - pad);

    // Row 2: [Play] time / length   [-] speed [+]   how it ended
    y += button_h + 4 * s;
    const std::string play_label = st.ended ? "Again" : st.paused ? "Play" : "Pause";
    play_ = {area.x + pad, y, 46 * s, button_h};
    cv.fill(play_, kButton);
    cv.frame(play_, kAccent, std::max(1, s));
    cv.text(play_.x + (play_.w - UiCanvas::text_width(play_label, s)) / 2, play_.y + 3 * s, play_label,
            kText, s);
    int x = play_.x + play_.w + 8 * s;
    const std::string time = clock_text(st.seconds) + " / " + clock_text(st.length);
    cv.text(x, y + 3 * s, time, kText, s);
    x += UiCanvas::text_width(time, s) + 12 * s;
    slower_ = {x, y, 14 * s, button_h};
    cv.fill(slower_, kButton);
    cv.text(slower_.x + 3 * s, slower_.y + 3 * s, "-", kText, s);
    x += slower_.w + 4 * s;
    const int speed_w = UiCanvas::text_width("0.25x", s);
    cv.text(x + (speed_w - UiCanvas::text_width(st.speed, s)) / 2, y + 3 * s, st.speed, kAccent, s);
    x += speed_w + 4 * s;
    faster_ = {x, y, 14 * s, button_h};
    cv.fill(faster_, kButton);
    cv.text(faster_.x + 3 * s, faster_.y + 3 * s, "+", kText, s);
    x += faster_.w + 12 * s;
    if (st.ended && !st.outcome.empty()) {
        const int right = area.x + area.w - pad;
        const int ow = UiCanvas::text_width(st.outcome, s);
        cv.text_clipped(std::max(x, right - ow), y + 3 * s, st.outcome, kAccent, s, right - std::max(x, right - ow));
    }

    // Seek bar.
    seek_ = {area.x + pad, y + button_h + 6 * s, area.w - 2 * pad, 8 * s};
    cv.fill(seek_, kTrack);
    const double fraction = st.length > 0.0 ? std::clamp(st.seconds / st.length, 0.0, 1.0) : 0.0;
    const int done = int(std::lround(fraction * seek_.w));
    cv.fill({seek_.x, seek_.y, done, seek_.h}, kAccent);
    cv.fill({seek_.x + std::max(0, done - 2 * s), seek_.y - 2 * s, 4 * s, seek_.h + 4 * s}, kText);

    // Keys.
    cv.text_clipped(area.x + pad, seek_.y + seek_.h + 5 * s, kHints, kDim, s, area.w - 2 * pad);
}

ReplayBarHit ReplayBar::hit(float x, float y) const {
    ReplayBarHit h;
    if (inside(play_, x, y)) h.kind = ReplayBarHit::Kind::PlayPause;
    else if (inside(slower_, x, y)) h.kind = ReplayBarHit::Kind::Slower;
    else if (inside(faster_, x, y)) h.kind = ReplayBarHit::Kind::Faster;
    else if (inside(close_, x, y)) h.kind = ReplayBarHit::Kind::Close;
    else {
        // The seek bar is easy to hit: a few pixels around it count.
        const UiRect grab{seek_.x, seek_.y - seek_.h, seek_.w, seek_.h * 3};
        if (seek_.w > 0 && inside(grab, x, y)) {
            h.kind = ReplayBarHit::Kind::Seek;
            h.fraction = std::clamp((x - seek_.x) / float(seek_.w), 0.0f, 1.0f);
        }
    }
    return h;
}

} // namespace skyroads
