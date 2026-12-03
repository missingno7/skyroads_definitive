// The run timer shown over a road: on a run and in the replay player.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

#include "gameplay_core.hpp"
#include "road_stats.hpp"
#include "ui_canvas.hpp"

namespace shell {

// The run timer at the top of the view: the time so far and the gap to
// the ghost at the same point of the road (green ahead, red behind).
class RunHud {
public:
    void draw(std::uint32_t ticks, std::optional<std::int64_t> gap, int window_height) {
        const int s = std::max(1, window_height / 300);
        const std::string time = skyroads::RoadStats::format_ticks(ticks ? ticks : 1u);
        std::string delta;
        skyroads::Rgba colour = skyroads::rgb(0xf2f2ff);
        if (gap) {
            const double seconds = double(*gap) / skyroads::kGameTicksPerSecond;
            char text[24];
            std::snprintf(text, sizeof text, "%+.2f", seconds);
            delta = text;
            colour = *gap < 0 ? skyroads::rgb(0x6fff9a) : *gap > 0 ? skyroads::rgb(0xff6f6f)
                                                                   : skyroads::rgb(0xf2f2ff);
        }
        const int pad = 4 * s;
        const int gap_w = delta.empty() ? 0 : 8 * s + skyroads::UiCanvas::text_width("+00.00", s);
        const int w = pad * 2 + skyroads::UiCanvas::text_width("00:00.00", s) + gap_w;
        const int h = pad * 2 + 8 * s;
        if (canvas_.width() != w || canvas_.height() != h) canvas_.resize(w, h);
        canvas_.clear(skyroads::rgb(0x0b0d26));
        canvas_.frame({0, 0, w, h}, skyroads::rgb(0x3fd0ff, 120), std::max(1, s / 2));
        canvas_.text(pad, pad, time, skyroads::rgb(0xf2f2ff), s);
        if (!delta.empty()) {
            canvas_.text(w - pad - skyroads::UiCanvas::text_width(delta, s), pad, delta, colour, s);
        }
    }
    const skyroads::UiCanvas& canvas() const { return canvas_; }

private:
    skyroads::UiCanvas canvas_;
};

} // namespace shell
