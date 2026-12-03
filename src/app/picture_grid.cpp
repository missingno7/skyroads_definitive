#include "picture_grid.hpp"

#include <algorithm>
#include <cmath>

namespace skyroads {

namespace {
const Rgba kPanel = rgb(0x10122e);
const Rgba kTile = rgb(0x1d2050);
const Rgba kAccent = rgb(0x3fd0ff);
const Rgba kAccent2 = rgb(0xff4fd8);
const Rgba kText = rgb(0xf2f2ff);
const Rgba kDim = rgb(0x9ea3d6);
} // namespace

void PictureGrid::set_tiles(std::vector<PictureTile> tiles) {
    tiles_ = std::move(tiles);
    cursor_ = 0;
    for (std::size_t i = 0; i < tiles_.size(); ++i) {
        if (tiles_[i].current) cursor_ = i;
    }
    scroll_ = 0;
    scroll_rest_ = 0;
    follow_cursor_ = true;
    hover_ = -1;
}

void PictureGrid::set_cursor(std::size_t index) {
    if (index < tiles_.size()) cursor_ = index;
    follow_cursor_ = true;
}

GridResult PictureGrid::handle(const GridInput& in) {
    using K = GridInput::Kind;
    GridResult r;
    const int n = int(tiles_.size());
    auto move = [&](int delta) {
        if (n == 0) return;
        cursor_ = std::size_t(std::clamp(int(cursor_) + delta, 0, n - 1));
        follow_cursor_ = true;
    };
    auto hit = [&](float x, float y) {
        for (std::size_t i = 0; i < rects_.size(); ++i) {
            if (rects_[i].w > 0 && rects_[i].contains(int(x), int(y))) return int(i);
        }
        return -1;
    };
    switch (in.kind) {
    case K::Left: move(-1); break;
    case K::Right: move(1); break;
    case K::Up: move(-columns_); break;
    case K::Down: move(columns_); break;
    case K::Confirm: if (n) r.chosen = int(cursor_); break;
    case K::Back: r.back = true; break;
    case K::Motion: hover_ = hit(in.x, in.y); break;
    case K::Wheel:
        scroll_ = std::max(0, scroll_ - int(std::round(in.y)));
        follow_cursor_ = false;
        break;
    case K::Scroll: {
        // The tiles move with the finger: down shows the rows above.
        scroll_rest_ += in.y;
        const int rows = int(scroll_rest_ / float(std::max(1, row_step_)));
        scroll_rest_ -= float(rows * row_step_);
        scroll_ = std::max(0, scroll_ - rows);
        follow_cursor_ = false;
        break;
    }
    case K::Click: {
        if (close_.contains(int(in.x), int(in.y))) {
            r.back = true;
            break;
        }
        const int h = hit(in.x, in.y);
        if (h >= 0) {
            cursor_ = std::size_t(h);
            r.chosen = h;
        } else if (!frame_.contains(int(in.x), int(in.y))) {
            r.back = true;  // a click outside closes it
        }
        break;
    }
    }
    return r;
}

void PictureGrid::draw(UiCanvas& cv, UiRect area, double t, const PictureSource& pictures) {
    cv.fill(area, rgb(0x000000, 150));
    const int s = std::max(1, std::min(area.w / 560, area.h / 360));
    const int pad = 8 * s;
    const int w = std::min(area.w - 4 * s, 600 * s);
    const int h = std::min(area.h - 4 * s, 380 * s);
    frame_ = {area.x + (area.w - w) / 2, area.y + (area.h - h) / 2, w, h};
    cv.fill(frame_, kPanel);
    cv.frame(frame_, rgb(0x3fd0ff, 160), std::max(1, s));
    int y = frame_.y + pad;
    cv.text_clipped(frame_.x + pad, y, title_, kAccent, s, frame_.w - 2 * pad - 20 * s);
    const int close = touch_ ? std::max(12 * s, touch_target_) : 12 * s;
    close_ = {frame_.x + frame_.w - pad - close + (touch_ ? pad / 2 : 0), y - 2 * s - (touch_ ? pad / 2 : 0), close,
              close};
    cv.fill(close_, kTile);
    cv.text(close_.x + (close - 8 * s) / 2, close_.y + (close - 8 * s) / 2, "x", kText, s);
    y = std::max(y + 12 * s, close_.y + close_.h + s);
    if (!message_.empty()) {
        cv.text_clipped(frame_.x + pad, y, message_, kDim, s, frame_.w - 2 * pad);
        y += 12 * s;
    }
    y += 2 * s;

    // Tiles: pictures at the world area's shape (320x138 shown 1.2x tall).
    const int grid_w = frame_.w - 2 * pad;
    columns_ = std::max(1, std::min(5, grid_w / (96 * s)));
    const int gap = 6 * s;
    const int tile_w = (grid_w - gap * (columns_ - 1)) / columns_;
    const int pic_h = tile_w * 138 * 6 / (320 * 5);
    const int tile_h = pic_h + 12 * s;
    const int grid_h = frame_.y + frame_.h - pad - y;
    rows_visible_ = std::max(1, (grid_h + gap) / (tile_h + gap));
    const int rows = (int(tiles_.size()) + columns_ - 1) / columns_;
    row_step_ = tile_h + gap;
    const int cursor_row = int(cursor_) / columns_;
    if (follow_cursor_) {
        if (cursor_row < scroll_) scroll_ = cursor_row;
        if (cursor_row >= scroll_ + rows_visible_) scroll_ = cursor_row - rows_visible_ + 1;
    }
    scroll_ = std::clamp(scroll_, 0, std::max(0, rows - rows_visible_));
    rects_.assign(tiles_.size(), UiRect{});
    for (std::size_t i = 0; i < tiles_.size(); ++i) {
        const int row = int(i) / columns_ - scroll_;
        if (row < 0 || row >= rows_visible_) continue;
        const int col = int(i) % columns_;
        const UiRect r{frame_.x + pad + col * (tile_w + gap), y + row * (tile_h + gap), tile_w, tile_h};
        rects_[i] = r;
        const PictureTile& tile = tiles_[i];
        const bool sel = i == cursor_;
        cv.fill(r, sel || int(i) == hover_ ? rgb(0x2a2f74) : kTile);
        const UiRect pic{r.x + s, r.y + s, r.w - 2 * s, pic_h - 2 * s};
        const PictureRef ref = tile.picture.empty() ? PictureRef{} : pictures(tile.picture);
        if (ref.rgba && !ref.rgba->empty()) {
            cv.blit_rgba(pic, *ref.rgba, ref.width, ref.height);
        } else {
            cv.vertical_gradient(pic, rgb(0x20245a), rgb(0x0a0c22));
            if (tile.picture.empty()) {
                // A plain tile (e.g. "Own picture..."): a plus sign.
                const int plus = std::max(6 * s, pic.h / 3);
                const int cx = pic.x + pic.w / 2, cy = pic.y + pic.h / 2;
                cv.fill({cx - plus / 2, cy - s / 2 - 1, plus, std::max(2, s)}, kAccent);
                cv.fill({cx - s / 2 - 1, cy - plus / 2, std::max(2, s), plus}, kAccent);
            }
        }
        cv.text_clipped(r.x + 4 * s, r.y + pic_h + 2 * s, (tile.current ? "> " : "") + tile.label,
                        tile.current ? kAccent2 : sel ? kText : kDim, s, r.w - 8 * s);
        if (sel) {
            const double pulse = 0.5 + 0.5 * std::sin(t * 4.0);
            cv.frame(r, rgb(0x3fd0ff, std::uint8_t(150 + 105 * pulse)), std::max(1, s));
        }
    }
}

} // namespace skyroads
