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
const char* const kTouchHints = "Drag the bar to seek, < > step";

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
int ReplayBar::height_for(int scale) const {
    const int b = button_h(scale);
    return 71 * scale + 2 * (b - 14 * scale);  // the two button rows grow with touch
}

int ReplayBar::min_width(int scale) const {
    const int s = scale;
    const int square = button_h(s);
    // Row 2 at its widest: [<] [Play] [>] time / length [-] speed [+] outcome.
    const int controls = square + 4 * s + std::max(46 * s, 2 * square) + 4 * s + square + 8 * s +
                         UiCanvas::text_width("0:00.00 / 0:00.00", s) + 12 * s + square + 4 * s +
                         UiCanvas::text_width("0.25x", s) + 4 * s + square + 12 * s +
                         UiCanvas::text_width("Finished 0:00.00", s);
    const int hints = UiCanvas::text_width(touch_ ? kTouchHints : kHints, s);
    return std::max(controls, hints) + 12 * s;
}

void ReplayBar::draw(UiCanvas& cv, UiRect area, const ReplayBarState& st, int s) {
    const int pad = 6 * s;
    cv.fill(area, kPanel);
    cv.frame(area, rgb(0x3fd0ff, 120), std::max(1, s));
    const int bh = button_h(s);
    const int ty = (bh - 8 * s) / 2;  // text inside a button row
    const int square = bh;            // square buttons ([x] [<] [>] [-] [+])
    auto button = [&](UiRect& r, int x, int y, int w, const std::string& label, bool framed) {
        r = {x, y, w, bh};
        cv.fill(r, kButton);
        if (framed) cv.frame(r, kAccent, std::max(1, s));
        cv.text(r.x + (r.w - UiCanvas::text_width(label, s)) / 2, r.y + ty, label, kText, s);
    };

    // Row 1: what is playing, [x].
    int y = area.y + pad;
    button(close_, area.x + area.w - pad - square, y, square, "x", false);
    cv.text_clipped(area.x + pad, y + ty, st.title, kDim, s, close_.x - 8 * s - area.x - pad);

    // Row 2: [<] [Play] [>] time / length   [-] speed [+]   how it ended
    y += bh + 4 * s;
    const std::string play_label = st.ended ? "Again" : st.paused ? "Play" : "Pause";
    int x = area.x + pad;
    button(back_, x, y, square, "<", false);
    x += square + 4 * s;
    button(play_, x, y, std::max(46 * s, 2 * square), play_label, true);
    x += play_.w + 4 * s;
    button(forward_, x, y, square, ">", false);
    x += square + 8 * s;
    const std::string time = clock_text(st.seconds) + " / " + clock_text(st.length);
    cv.text(x, y + ty, time, kText, s);
    x += UiCanvas::text_width(time, s) + 12 * s;
    button(slower_, x, y, square, "-", false);
    x += slower_.w + 4 * s;
    const int speed_w = UiCanvas::text_width("0.25x", s);
    cv.text(x + (speed_w - UiCanvas::text_width(st.speed, s)) / 2, y + ty, st.speed, kAccent, s);
    x += speed_w + 4 * s;
    button(faster_, x, y, square, "+", false);
    x += faster_.w + 12 * s;
    if (st.ended && !st.outcome.empty()) {
        // "Finished 0:42.31"; in a row too short for it, the word alone (the
        // time is the clock's, now at the end).
        const int right = area.x + area.w - pad;
        const bool whole = UiCanvas::text_width(st.outcome, s) <= right - x;
        const std::string outcome = whole ? st.outcome : st.outcome.substr(0, st.outcome.find(' '));
        const int ow = UiCanvas::text_width(outcome, s);
        cv.text_clipped(std::max(x, right - ow), y + 3 * s, outcome, kAccent, s, right - std::max(x, right - ow));
    }

    // Seek bar.
    seek_ = {area.x + pad, y + bh + 6 * s, area.w - 2 * pad, 8 * s};
    cv.fill(seek_, kTrack);
    const double fraction = st.length > 0.0 ? std::clamp(st.seconds / st.length, 0.0, 1.0) : 0.0;
    const int done = int(std::lround(fraction * seek_.w));
    cv.fill({seek_.x, seek_.y, done, seek_.h}, kAccent);
    cv.fill({seek_.x + std::max(0, done - 2 * s), seek_.y - 2 * s, 4 * s, seek_.h + 4 * s}, kText);

    // Keys (or, with a finger, what the bar does).
    cv.text_clipped(area.x + pad, seek_.y + seek_.h + 5 * s, touch_ ? kTouchHints : kHints, kDim, s,
                    area.w - 2 * pad);
}

ReplayBarHit ReplayBar::hit(float x, float y) const {
    ReplayBarHit h;
    if (inside(play_, x, y)) h.kind = ReplayBarHit::Kind::PlayPause;
    else if (inside(slower_, x, y)) h.kind = ReplayBarHit::Kind::Slower;
    else if (inside(faster_, x, y)) h.kind = ReplayBarHit::Kind::Faster;
    else if (inside(close_, x, y)) h.kind = ReplayBarHit::Kind::Close;
    else if (inside(back_, x, y)) h.kind = ReplayBarHit::Kind::StepBack;
    else if (inside(forward_, x, y)) h.kind = ReplayBarHit::Kind::StepForward;
    else {
        // The seek bar is easy to hit: a few pixels around it count (a touch
        // target's height with a finger).
        const int grab_h = std::max(seek_.h * 3, touch_ ? touch_target_ : 0);
        const UiRect grab{seek_.x, seek_.y + seek_.h / 2 - grab_h / 2, seek_.w, grab_h};
        if (seek_.w > 0 && inside(grab, x, y)) {
            h.kind = ReplayBarHit::Kind::Seek;
            h.fraction = std::clamp((x - seek_.x) / float(seek_.w), 0.0f, 1.0f);
        }
    }
    return h;
}

double ReplayBar::seek_fraction(float x) const {
    return seek_.w > 0 ? std::clamp((x - seek_.x) / float(seek_.w), 0.0f, 1.0f) : 0.0;
}

} // namespace skyroads
