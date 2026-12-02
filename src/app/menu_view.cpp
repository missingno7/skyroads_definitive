#include "menu_view.hpp"

#include <algorithm>
#include <cmath>

namespace skyroads {

namespace {
const Rgba kPanel = rgb(0x10122e);
const Rgba kRow = rgb(0x1d2050);
const Rgba kRowSel = rgb(0x2a2f74);
const Rgba kAccent = rgb(0x3fd0ff);
const Rgba kText = rgb(0xf2f2ff);
const Rgba kDim = rgb(0x9ea3d6);
} // namespace

void MenuView::set_actions(std::vector<std::string> actions) {
    actions_ = std::move(actions);
    if (cursor_ >= actions_.size()) cursor_ = 0;
}

int MenuView::action_at(float x, float y) const {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (rows_[i].contains(int(x), int(y))) return int(i);
    }
    return -1;
}

MenuResult MenuView::handle(const LauncherInput& in) {
    using K = LauncherInput::Kind;
    MenuResult r;
    const int n = int(actions_.size());
    switch (in.kind) {
    case K::Up:
    case K::Left:
        if (n) cursor_ = std::size_t((int(cursor_) + n - 1) % n);
        break;
    case K::Down:
    case K::Right:
        if (n) cursor_ = std::size_t((int(cursor_) + 1) % n);
        break;
    case K::Confirm:
        if (n) r.chosen = int(cursor_);
        break;
    case K::Back: r.back = true; break;
    case K::Motion: hover_ = action_at(in.x, in.y); break;
    case K::Click:
    case K::DoubleClick: {
        const int hit = action_at(in.x, in.y);
        if (hit >= 0) {
            cursor_ = std::size_t(hit);
            r.chosen = hit;
        }
        break;
    }
    default: break;
    }
    return r;
}

namespace {
// A long subtitle (a pack map's name) wraps to a second line.
int subtitle_lines(const std::string& subtitle, int s, int width) {
    if (subtitle.empty()) return 0;
    return std::clamp(int(UiCanvas::wrap(subtitle, s, width - 20 * s).size()), 1, 2);
}
} // namespace

int MenuView::preferred_height(int s, int width) const {
    int h = 10 * s + 18 * s;                       // padding + title
    if (const int n = subtitle_lines(subtitle_, s, width)) h += 11 * s * n + 5 * s;
    if (!highlight_.empty()) h += 16 * s;
    h += int(lines_.size()) * 12 * s + (lines_.empty() ? 0 : 6 * s);
    h += int(actions_.size()) * (row_height(s) + 2 * s) + 10 * s;
    return h;
}

void MenuView::draw(UiCanvas& cv, UiRect area, double t) {
    // Same scale the shell used for preferred_height().
    const int s = std::max(1, area.w / 260);
    cv.fill(area, kPanel);
    cv.frame(area, rgb(0x3fd0ff, 160), std::max(1, s));
    const int pad = 10 * s;
    int y = area.y + pad;
    cv.text_clipped(area.x + pad, y, title_, kAccent, 2 * s, area.w - 2 * pad);
    y += 18 * s;
    if (const int n = subtitle_lines(subtitle_, s, area.w)) {
        cv.text_wrapped(area.x + pad, y, subtitle_, kDim, s, area.w - 2 * pad, n, 11 * s);
        y += 11 * s * n + 5 * s;
    }
    if (!highlight_.empty()) {
        const double pulse = 0.6 + 0.4 * std::sin(t * 5.0);
        cv.text_clipped(area.x + pad, y + 2 * s, highlight_,
                        rgb(0xff4fd8, std::uint8_t(255 * pulse)), s, area.w - 2 * pad);
        y += 16 * s;
    }
    for (const MenuLine& line : lines_) {
        cv.text_clipped(area.x + pad, y, line.label, kDim, s, area.w / 2);
        if (!line.value.empty()) {
            const int vw = UiCanvas::text_width(line.value, s);
            cv.text(area.x + area.w - pad - vw, y, line.value, line.colour, s);
        }
        y += 12 * s;
    }
    if (!lines_.empty()) y += 6 * s;
    rows_.assign(actions_.size(), UiRect{});
    for (std::size_t i = 0; i < actions_.size(); ++i) {
        const UiRect row{area.x + pad, y, area.w - 2 * pad, row_height(s)};
        rows_[i] = row;
        const bool sel = i == cursor_;
        cv.fill(row, sel ? kRowSel : int(i) == hover_ ? rgb(0x24286a) : kRow);
        cv.text_clipped(row.x + 8 * s, row.y + (row.h - 8 * s) / 2, actions_[i], sel ? kText : kDim, s,
                        row.w - 16 * s);
        if (sel) {
            const double pulse = 0.5 + 0.5 * std::sin(t * 4.0);
            cv.frame(row, rgb(0x3fd0ff, std::uint8_t(120 + 120 * pulse)), std::max(1, s));
        }
        y += row.h + 2 * s;
    }
}

} // namespace skyroads
