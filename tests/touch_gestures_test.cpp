// TouchGestures: taps, double taps, long presses, drag scrolling, flick
// glides, two-finger scroll and zoom, all in window points with dp = 2.
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "touch_gestures.hpp"

namespace {

using skyroads::TouchGesture;
using skyroads::TouchGestures;
using Kind = TouchGesture::Kind;

int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

std::vector<TouchGesture> all;
void take(const std::vector<TouchGesture>& g) { all.insert(all.end(), g.begin(), g.end()); }

int count(Kind k) {
    int n = 0;
    for (const auto& g : all) n += g.kind == k;
    return n;
}

float scrolled_y() {
    float y = 0;
    for (const auto& g : all)
        if (g.kind == Kind::Scroll) y += g.dy;
    return y;
}

} // namespace

int main() {
    constexpr float dp = 2.0f;
    {   // A tap: down and up in place, quickly. Wobble inside the slop is fine.
        TouchGestures t(dp);
        all.clear();
        take(t.down(1, 100, 100, 1000));
        take(t.move(1, 105, 103, 1050));
        take(t.up(1, 105, 103, 1100));
        check(count(Kind::Tap) == 1 && all.back().taps == 1 && all.back().x == 100, "tap");
        check(count(Kind::Scroll) == 0, "a tap does not scroll");
        // A second tap soon after, nearby: a double tap. A third starts afresh.
        take(t.down(2, 110, 104, 1300));
        take(t.up(2, 110, 104, 1350));
        check(count(Kind::Tap) == 2 && all.back().taps == 2, "double tap");
        take(t.down(3, 110, 104, 1500));
        take(t.up(3, 110, 104, 1550));
        check(all.back().taps == 1, "third tap is a new single tap");
        // Too late for a double tap.
        take(t.down(4, 110, 104, 3000));
        take(t.up(4, 110, 104, 3050));
        check(all.back().taps == 1, "late second tap is single");
    }
    {   // A long press: held still, reported once while held; no tap on lift.
        TouchGestures t(dp);
        all.clear();
        take(t.down(1, 50, 60, 0));
        take(t.tick(200));
        check(count(Kind::LongPress) == 0, "not yet a long press");
        take(t.tick(460));
        take(t.tick(900));
        take(t.up(1, 50, 60, 1000));
        check(count(Kind::LongPress) == 1 && count(Kind::Tap) == 0, "long press");
    }
    {   // A drag scrolls with the finger, from the slop edge on; slow release: no glide.
        TouchGestures t(dp);
        all.clear();
        take(t.down(1, 100, 300, 0));
        for (int i = 1; i <= 20; ++i) take(t.move(1, 100, 300.0f - 10.0f * i, uint64_t(i) * 16));
        take(t.move(1, 100, 100, 1000));  // held still, then
        take(t.move(1, 100, 100, 1200));
        take(t.up(1, 100, 100, 1210));
        check(count(Kind::Tap) == 0 && count(Kind::LongPress) == 0, "a drag is neither tap nor long press");
        // The first 20 points (the 10 dp tap slop) do not scroll; from there on
        // the content moves exactly with the finger.
        check(std::fabs(scrolled_y() - (-180.0f)) < 0.01f, "content follows the finger past the slop");
        check(!t.gliding(), "a slow release does not glide");
    }
    {   // A flick glides on and slows to a stop.
        TouchGestures t(dp);
        all.clear();
        take(t.down(1, 100, 600, 0));
        for (int i = 1; i <= 6; ++i) take(t.move(1, 100, 600.0f - 40.0f * i, uint64_t(i) * 16));
        take(t.up(1, 100, 360, 100));
        check(t.gliding(), "a flick glides");
        const float dragged = scrolled_y();
        uint64_t ms = 100;
        while (t.gliding() && ms < 10000) take(t.tick(ms += 16));
        const float glide = scrolled_y() - dragged;
        check(!t.gliding() && glide < -200.0f, "the glide carries on in the flick's direction and stops");
        // A touch during a glide stops it and is not a tap.
        all.clear();
        take(t.down(2, 100, 600, 20000));
        for (int i = 1; i <= 6; ++i) take(t.move(2, 100, 600.0f - 40.0f * i, 20000 + uint64_t(i) * 16));
        take(t.up(2, 100, 360, 20100));
        take(t.down(3, 100, 300, 20150));
        check(!t.gliding(), "a touch stops the glide");
        take(t.up(3, 100, 300, 20200));
        check(count(Kind::Tap) == 0, "the stopping touch is not a tap");
    }
    {   // Two fingers: scroll by their centre, zoom by their spread; never a tap.
        TouchGestures t(dp);
        all.clear();
        take(t.down(1, 100, 100, 0));
        take(t.down(2, 200, 100, 10));
        take(t.move(1, 100, 150, 30));
        take(t.move(2, 200, 150, 30));
        check(std::fabs(scrolled_y() - 50.0f) < 0.01f, "two-finger scroll");
        float zoom = 1.0f;
        take(t.move(1, 50, 150, 60));
        take(t.move(2, 250, 150, 60));
        for (const auto& g : all)
            if (g.kind == Kind::Zoom) zoom *= g.zoom;
        check(std::fabs(zoom - 2.0f) < 0.01f, "spreading two fingers zooms in");
        take(t.up(1, 50, 150, 100));
        take(t.up(2, 250, 150, 110));
        check(count(Kind::Tap) == 0 && count(Kind::LongPress) == 0, "two fingers are not a tap");
    }
    {   // Pointer mode (the editor's canvas): one finger presses, drags and
        // lifts at once; a second finger cancels that press and scrolls.
        TouchGestures t(dp);
        t.set_pointer_mode(true);
        all.clear();
        take(t.down(1, 100, 100, 0));
        take(t.move(1, 102, 130, 20));
        take(t.up(1, 102, 130, 40));
        check(count(Kind::Press) == 1 && count(Kind::Drag) == 1 && count(Kind::Lift) == 1 &&
                  count(Kind::Cancel) == 0,
              "one finger presses, drags and lifts");
        all.clear();
        take(t.down(1, 100, 100, 100));
        take(t.down(2, 200, 100, 110));
        check(count(Kind::Press) == 1 && count(Kind::Cancel) == 1 && count(Kind::Lift) == 0,
              "a second finger cancels the press");
        take(t.move(1, 100, 140, 130));
        take(t.move(2, 200, 140, 130));
        take(t.up(1, 100, 140, 150));
        take(t.up(2, 200, 140, 160));
        check(std::fabs(scrolled_y() - 40.0f) < 0.01f && count(Kind::Lift) == 0 && count(Kind::Drag) == 0,
              "then the two fingers scroll, and lifting them draws nothing");
    }
    if (failures != 0) return EXIT_FAILURE;
    std::cout << "PASS touch-gestures\n";
    return 0;
}
