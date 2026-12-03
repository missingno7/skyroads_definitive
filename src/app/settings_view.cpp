#include "settings_view.hpp"

#include <algorithm>
#include <cmath>

namespace skyroads {

namespace {
const Rgba kPanel = rgb(0x10122e);
const Rgba kRow = rgb(0x1d2050);
const Rgba kRowSel = rgb(0x2a2f74);
const Rgba kAccent = rgb(0x3fd0ff);
const Rgba kAccent2 = rgb(0xff4fd8);
const Rgba kText = rgb(0xf2f2ff);
const Rgba kDim = rgb(0x9ea3d6);
} // namespace

void SettingsView::set_items(std::vector<SettingItem> items) {
    items_ = std::move(items);
    if (cursor_ >= items_.size()) cursor_ = 0;
}

SettingItem* SettingsView::find(const std::string& key) {
    for (auto& item : items_) {
        if (item.key == key) return &item;
    }
    return nullptr;
}

SettingsResult SettingsView::step(int index, int delta) {
    SettingsResult r;
    if (index < 0 || std::size_t(index) >= items_.size()) return r;
    SettingItem& item = items_[std::size_t(index)];
    if (!item.enabled || item.choices.empty()) return r;
    const int n = int(item.choices.size());
    const int next = item.wraps ? ((item.value + delta) % n + n) % n : std::clamp(item.value + delta, 0, n - 1);
    if (next == item.value) return r;
    item.value = next;
    r.changed = index;
    return r;
}

SettingsResult SettingsView::set_level(int index, float x) {
    SettingsResult r;
    if (index < 0 || std::size_t(index) >= items_.size() || std::size_t(index) >= bars_.size()) return r;
    SettingItem& item = items_[std::size_t(index)];
    const UiRect& bar = bars_[std::size_t(index)];
    if (!item.slider || !item.enabled || bar.w <= 0 || item.choices.size() < 2) return r;
    // The level under the pointer (the left end is the first).
    const int steps = int(item.choices.size()) - 1;
    const double at = double(x - float(bar.x)) / double(bar.w);
    const int value = std::clamp(int(std::lround(at * steps)), 0, steps);
    if (value == item.value) return r;
    item.value = value;
    r.changed = index;
    return r;
}

int SettingsView::item_at(float x, float y) const {
    if (!list_.contains(int(x), int(y))) return -1;  // rows scrolled out of the list
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (rows_[i].contains(int(x), int(y))) return int(i);
    }
    return -1;
}

void SettingsView::scroll_by(int pixels) {
    scroll_ = std::clamp(scroll_ + pixels, 0, std::max(0, content_h_ - list_.h));
}

void SettingsView::keep_cursor_visible() {
    keep_visible_ = true;
}

SettingsResult SettingsView::handle(const LauncherInput& in) {
    using K = LauncherInput::Kind;
    SettingsResult r;
    const int n = int(items_.size());
    if ((in.kind == K::Click || in.kind == K::DoubleClick) && close_.contains(int(in.x), int(in.y))) {
        r.close = true;
        return r;
    }
    if (n == 0) {
        r.close = in.kind == K::Back || in.kind == K::Confirm;
        return r;
    }
    switch (in.kind) {
    case K::Up:
        cursor_ = std::size_t((int(cursor_) + n - 1) % n);
        keep_cursor_visible();
        break;
    case K::Down:
        cursor_ = std::size_t((int(cursor_) + 1) % n);
        keep_cursor_visible();
        break;
    case K::Left: return step(int(cursor_), -1);
    case K::Right:
    case K::Confirm: return step(int(cursor_), 1);
    case K::Back: r.close = true; break;
    case K::Motion: hover_ = item_at(in.x, in.y); break;
    case K::Drag:
        // Held on a bar: the level follows the pointer along it, wherever
        // it is up or down.
        if (dragging_ >= 0) return set_level(dragging_, in.x);
        hover_ = item_at(in.x, in.y);
        break;
    case K::Release: dragging_ = -1; break;
    case K::Wheel: scroll_by(-int(std::round(in.y)) * wheel_step_); break;
    case K::Scroll: scroll_by(-int(std::round(in.y))); break;
    case K::Click:
    case K::DoubleClick: {
        // The "<" end of a value steps back; anywhere else on the row on.
        const int hit = item_at(in.x, in.y);
        if (hit >= 0) {
            cursor_ = std::size_t(hit);
            const UiRect& bar = bars_[std::size_t(hit)];
            const SettingItem& item = items_[std::size_t(hit)];
            if (item.slider && item.enabled && bar.w > 0 && bar.contains(int(in.x), int(in.y))) {
                // A press on a bar: that level, and the bar is held until
                // the button is let go (K::Drag).
                dragging_ = hit;
                return set_level(hit, in.x);
            }
            const UiRect& back = back_[std::size_t(hit)];
            return step(hit, back.contains(int(in.x), int(in.y)) ? -1 : 1);
        }
        break;
    }
    case K::Editor: {  // right click cycles backwards
        const int hit = item_at(in.x, in.y);
        if (hit >= 0) {
            cursor_ = std::size_t(hit);
            return step(hit, -1);
        }
        break;
    }
    default: break;
    }
    return r;
}

void SettingsView::draw(UiCanvas& cv, UiRect area, double t, bool compact) {
    const int s = std::max(1, std::min(area.w / 360, area.h / 300));
    cv.fill(area, kPanel);
    cv.frame(area, rgb(0x3fd0ff, 160), std::max(1, s));
    const int pad = 10 * s;
    // Close: a square in the corner (a touch target with a finger).
    const int close_size = std::max(14 * s, touch_ ? touch_target_ : 0);
    close_ = {area.x + area.w - close_size - s, area.y + s, close_size, close_size};
    cv.fill(close_, rgb(0x1d2050, 220));
    cv.text(close_.x + (close_.w - 8 * s) / 2, close_.y + (close_.h - 8 * s) / 2, "x", kAccent, s);
    // The title; by touch beside the (finger-sized) close square, in its
    // middle, so the two make one header row.
    const int title_scale = compact ? s : 2 * s;
    const int title_y = touch_ ? std::max(area.y + s, close_.y + (close_.h - 8 * title_scale) / 2) : area.y + pad;
    cv.text(area.x + pad, title_y, title_, kAccent, title_scale);

    // The list starts under the title and the close square (close_ is in
    // canvas coordinates already).
    const int top = std::max(area.y + pad + (compact ? 14 : 24) * s, close_.y + close_.h + 2 * s);
    const int bottom = area.y + area.h - (compact ? 26 : 34) * s;
    list_ = {area.x, top, area.w, std::max(1, bottom - top)};
    // Rows share the room there is: taller (up to 18 units) when the panel is
    // roomy, never shorter than the text needs (or a touch target with a
    // finger). What does not fit scrolls.
    int sections = 0;
    {
        std::string seen;
        for (const SettingItem& item : items_) {
            if (item.section != seen) ++sections;
            seen = item.section;
        }
    }
    const int min_row = std::max((compact ? 11 : 13) * s, touch_ ? touch_target_ : 0);
    const int room = list_.h - sections * 13 * s;
    const int row_h = items_.empty() ? min_row : std::clamp(room / int(items_.size()), min_row,
                                                            std::max(min_row, 18 * s));
    wheel_step_ = row_h;
    const int label_w = area.w * 45 / 100;
    rows_.assign(items_.size(), UiRect{});
    back_.assign(items_.size(), UiRect{});
    bars_.assign(items_.size(), UiRect{});
    // Lay the rows out in content coordinates first (for the scroll range).
    std::vector<int> row_y(items_.size(), 0), head_y(items_.size(), -1);
    {
        int y = 0;
        std::string section;
        for (std::size_t i = 0; i < items_.size(); ++i) {
            if (items_[i].section != section) {
                section = items_[i].section;
                if (!compact || i > 0) y += 3 * s;
                head_y[i] = y;
                y += 10 * s;
            }
            row_y[i] = y;
            y += row_h;
        }
        content_h_ = y;
    }
    if (keep_visible_ && cursor_ < items_.size()) {
        const int y = row_y[cursor_];
        if (y < scroll_) scroll_ = y;
        if (y + row_h > scroll_ + list_.h) scroll_ = y + row_h - list_.h;
        keep_visible_ = false;
    }
    scroll_by(0);
    cv.set_clip(list_);
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const SettingItem& item = items_[i];
        const int y = list_.y + row_y[i] - scroll_;
        if (head_y[i] >= 0) cv.text(area.x + pad, list_.y + head_y[i] - scroll_, item.section, kAccent2, s);
        if (y + row_h <= list_.y || y >= list_.y + list_.h) continue;
        const UiRect row{area.x + pad, y, area.w - 2 * pad, row_h - s};
        rows_[i] = row;
        const bool sel = i == cursor_;
        cv.fill(row, sel ? kRowSel : (int(i) == hover_ ? rgb(0x24286a) : kRow));
        cv.text_clipped(row.x + 6 * s, row.y + (row.h - 8 * s) / 2, item.label,
                        item.enabled ? kText : kDim, s, label_w - 8 * s);
        if (!item.choices.empty()) {
            // "<" and ">" ends: tap the first to go back.
            const int end_w = std::max(16 * s, touch_ ? row.h : 0);
            const UiRect back{row.x + label_w - 4 * s, row.y, end_w, row.h};
            const UiRect next{row.x + row.w - end_w, row.y, end_w, row.h};
            back_[i] = back;
            const Rgba ends = item.enabled ? (sel ? kAccent : kDim) : kDim;
            cv.fill(back, rgb(0x000000, 40));
            cv.fill(next, rgb(0x000000, 40));
            cv.text(back.x + (back.w - 8 * s) / 2, row.y + (row.h - 8 * s) / 2, "<", ends, s);
            cv.text(next.x + (next.w - 8 * s) / 2, row.y + (row.h - 8 * s) / 2, ">", ends, s);
            const int vx = back.x + back.w + 4 * s, vw = next.x - vx - 4 * s;
            if (item.slider && item.choices.size() > 1) {
                // Segments, one per step, lit up to the level.
                const int steps = int(item.choices.size()) - 1;
                const int gap = std::max(1, s);
                const int seg_h = std::max(3 * s, row.h / 2);
                const int seg_w = std::max(1, (vw - gap * (steps - 1)) / steps);
                const int bar_w = seg_w * steps + gap * (steps - 1);
                const UiRect bar{vx + (vw - bar_w) / 2, row.y + (row.h - seg_h) / 2, bar_w, seg_h};
                bars_[i] = {bar.x, row.y, bar.w, row.h};
                const Rgba lit = item.enabled ? (sel ? kAccent : kText) : kDim;
                for (int k = 0; k < steps; ++k) {
                    const UiRect seg{bar.x + k * (seg_w + gap), bar.y, seg_w, seg_h};
                    if (k < item.value) {
                        cv.fill(seg, lit);
                    } else {
                        cv.fill(seg, rgb(0x000000, 70));
                        cv.frame(seg, rgb(0x9ea3d6, 90), 1);
                    }
                }
            } else {
                const std::string value = item.choices[std::size_t(item.value) % item.choices.size()];
                cv.text_clipped(vx + std::max(0, (vw - UiCanvas::text_width(value, s)) / 2),
                                row.y + (row.h - 8 * s) / 2, value,
                                item.enabled ? (sel ? kAccent : kText) : kDim, s, vw);
            }
        }
        if (sel) {
            const double pulse = 0.5 + 0.5 * std::sin(t * 4.0);
            cv.frame(row, rgb(0x3fd0ff, std::uint8_t(120 + 120 * pulse)), std::max(1, s));
        }
    }
    cv.clear_clip();
    if (content_h_ > list_.h) {
        // Where the list is: a thin bar at the right edge.
        const int bar_h = std::max(8 * s, list_.h * list_.h / content_h_);
        const int bar_y = list_.y + (list_.h - bar_h) * scroll_ / std::max(1, content_h_ - list_.h);
        cv.fill({area.x + area.w - 3 * s, bar_y, 2 * s, bar_h}, rgb(0x3fd0ff, 160));
    }
    if (cursor_ < items_.size() && !items_[cursor_].help.empty()) {
        cv.text_clipped(area.x + pad, area.y + area.h - (compact ? 22 : 28) * s,
                        items_[cursor_].help, kDim, s, area.w - 2 * pad);
    }
    cv.text_clipped(area.x + pad, area.y + area.h - 12 * s,
                    touch_ ? std::string("Tap a setting to change it, < to go back") : footer_, kAccent, s,
                    area.w - 2 * pad);
}

} // namespace skyroads
