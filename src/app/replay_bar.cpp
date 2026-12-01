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

int scale_for(int width) { return std::max(1, width / 360); }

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

int ReplayBar::height_for(int width) { return 52 * scale_for(width); }

void ReplayBar::draw(UiCanvas& cv, UiRect area, const ReplayBarState& st) {
    const int s = scale_for(area.w);
    const int pad = 6 * s;
    cv.fill(area, kPanel);
    cv.frame(area, rgb(0x3fd0ff, 120), std::max(1, s));

    // Top row: [Play] time / length   [-] speed [+]   title   [Close]
    const int row_y = area.y + pad;
    const int button_h = 14 * s;
    const std::string play_label = st.ended ? "Again" : st.paused ? "Play" : "Pause";
    play_ = {area.x + pad, row_y, 46 * s, button_h};
    cv.fill(play_, kButton);
    cv.frame(play_, kAccent, std::max(1, s));
    cv.text(play_.x + (play_.w - UiCanvas::text_width(play_label, s)) / 2, play_.y + 3 * s, play_label,
            kText, s);

    int x = play_.x + play_.w + 8 * s;
    const std::string time = clock_text(st.seconds) + " / " + clock_text(st.length);
    cv.text(x, row_y + 3 * s, time, kText, s);
    x += UiCanvas::text_width(time, s) + 12 * s;

    slower_ = {x, row_y, 14 * s, button_h};
    cv.fill(slower_, kButton);
    cv.text(slower_.x + 4 * s, slower_.y + 3 * s, "-", kText, s);
    x += slower_.w + 4 * s;
    const int speed_w = UiCanvas::text_width("0.25x", s);
    cv.text(x + (speed_w - UiCanvas::text_width(st.speed, s)) / 2, row_y + 3 * s, st.speed, kAccent, s);
    x += speed_w + 4 * s;
    faster_ = {x, row_y, 14 * s, button_h};
    cv.fill(faster_, kButton);
    cv.text(faster_.x + 4 * s, faster_.y + 3 * s, "+", kText, s);
    x += faster_.w + 12 * s;

    close_ = {area.x + area.w - pad - 14 * s, row_y, 14 * s, button_h};
    cv.fill(close_, kButton);
    cv.text(close_.x + 4 * s, close_.y + 3 * s, "x", kText, s);

    const std::string right = st.ended && !st.outcome.empty() ? st.outcome : st.title;
    const int right_w = UiCanvas::text_width(right, s);
    const int right_x = std::max(x, close_.x - 8 * s - right_w);
    cv.text_clipped(right_x, row_y + 3 * s, right, st.ended ? kAccent : kDim, s, close_.x - 8 * s - right_x);

    // Seek bar.
    seek_ = {area.x + pad, row_y + button_h + 6 * s, area.w - 2 * pad, 8 * s};
    cv.fill(seek_, kTrack);
    const double fraction = st.length > 0.0 ? std::clamp(st.seconds / st.length, 0.0, 1.0) : 0.0;
    const int done = int(std::lround(fraction * seek_.w));
    cv.fill({seek_.x, seek_.y, done, seek_.h}, kAccent);
    cv.fill({seek_.x + std::max(0, done - 2 * s), seek_.y - 2 * s, 4 * s, seek_.h + 4 * s}, kText);

    // Hints.
    cv.text_clipped(area.x + pad, seek_.y + seek_.h + 4 * s,
                    "Space Pause  Left/Right Seek  Up/Down Speed  Esc Back", kDim, s,
                    area.w - 2 * pad);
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
