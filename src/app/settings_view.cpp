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
    item.value = ((item.value + delta) % n + n) % n;
    r.changed = index;
    return r;
}

int SettingsView::item_at(float x, float y) const {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (rows_[i].contains(int(x), int(y))) return int(i);
    }
    return -1;
}

SettingsResult SettingsView::handle(const LauncherInput& in) {
    using K = LauncherInput::Kind;
    SettingsResult r;
    const int n = int(items_.size());
    if (n == 0) {
        r.close = in.kind == K::Back || in.kind == K::Confirm;
        return r;
    }
    switch (in.kind) {
    case K::Up: cursor_ = std::size_t((int(cursor_) + n - 1) % n); break;
    case K::Down: cursor_ = std::size_t((int(cursor_) + 1) % n); break;
    case K::Left: return step(int(cursor_), -1);
    case K::Right:
    case K::Confirm: return step(int(cursor_), 1);
    case K::Back: r.close = true; break;
    case K::Motion: hover_ = item_at(in.x, in.y); break;
    case K::Click:
    case K::DoubleClick: {
        const int hit = item_at(in.x, in.y);
        if (hit >= 0) {
            cursor_ = std::size_t(hit);
            return step(hit, 1);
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
    cv.text(area.x + pad, area.y + pad, title_, kAccent, compact ? s : 2 * s);
    int y = area.y + pad + (compact ? 14 : 24) * s;
    const int bottom = area.y + area.h - (compact ? 26 : 34) * s;
    // Rows share the room there is: taller (up to 18 units) when the panel
    // is roomy, never shorter than the text needs.
    int sections = 0;
    {
        std::string seen;
        for (const SettingItem& item : items_) {
            if (item.section != seen) ++sections;
            seen = item.section;
        }
    }
    const int min_row = (compact ? 11 : 13) * s;
    const int room = bottom - y - sections * 13 * s;
    const int row_h = items_.empty() ? min_row : std::clamp(room / int(items_.size()), min_row, 18 * s);
    const int label_w = area.w * 45 / 100;
    rows_.assign(items_.size(), UiRect{});
    std::string section;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (y + row_h > bottom) {
            cv.note_text_problem("left out: setting " + items_[i].label);
            continue;
        }
        const SettingItem& item = items_[i];
        if (item.section != section) {
            section = item.section;
            if (!compact || i > 0) y += 3 * s;
            cv.text(area.x + pad, y, section, kAccent2, s);
            y += 10 * s;
        }
        const UiRect row{area.x + pad, y, area.w - 2 * pad, row_h - s};
        rows_[i] = row;
        const bool sel = i == cursor_;
        cv.fill(row, sel ? kRowSel : (int(i) == hover_ ? rgb(0x24286a) : kRow));
        cv.text_clipped(row.x + 6 * s, row.y + (row.h - 8 * s) / 2, item.label,
                        item.enabled ? kText : kDim, s, label_w - 8 * s);
        const std::string value = item.choices.empty() ? std::string()
            : "< " + item.choices[std::size_t(item.value) % item.choices.size()] + " >";
        cv.text_clipped(row.x + label_w, row.y + (row.h - 8 * s) / 2, value,
                        item.enabled ? (sel ? kAccent : kText) : kDim, s, row.w - label_w - 6 * s);
        if (sel) {
            const double pulse = 0.5 + 0.5 * std::sin(t * 4.0);
            cv.frame(row, rgb(0x3fd0ff, std::uint8_t(120 + 120 * pulse)), std::max(1, s));
        }
        y += row_h;
    }
    if (cursor_ < items_.size() && !items_[cursor_].help.empty()) {
        cv.text_clipped(area.x + pad, area.y + area.h - (compact ? 22 : 28) * s,
                        items_[cursor_].help, kDim, s, area.w - 2 * pad);
    }
    cv.text_clipped(area.x + pad, area.y + area.h - 12 * s, footer_, kAccent, s, area.w - 2 * pad);
}

} // namespace skyroads
