#include "library_view.hpp"

#include "road_stats.hpp"

#include <algorithm>
#include <cmath>

namespace skyroads {

namespace {
const Rgba kBgTop = rgb(0x05061a);
const Rgba kBgBottom = rgb(0x1a0b2e);
const Rgba kPanel = rgb(0x14163a, 230);
const Rgba kCard = rgb(0x1d2050);
const Rgba kCardHover = rgb(0x272b6a);
const Rgba kAccent = rgb(0x3fd0ff);
const Rgba kAccent2 = rgb(0xff4fd8);
const Rgba kText = rgb(0xf2f2ff);
const Rgba kDim = rgb(0x9ea3d6);
const Rgba kWarn = rgb(0xffc24f);
const Rgba kBad = rgb(0xff5f5f);
const Rgba kGood = rgb(0x6fff9a);

std::string lower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    }
    return s;
}

// Recognized editions need no badge; only unusual states are shown.
const char* compat_badge(const std::string& c) {
    if (c == "compatible") return "Unknown version";
    if (c == "incomplete") return "Files missing";
    return "";
}

Rgba compat_color(const std::string& c) {
    return c == "compatible" ? kWarn : kBad;
}

const char* sort_name(LibraryView::Sort s) {
    switch (s) {
    case LibraryView::Sort::Title: return "title";
    case LibraryView::Sort::Year: return "year";
    case LibraryView::Sort::Language: return "language";
    case LibraryView::Sort::Completion: return "progress";
    }
    return "";
}
} // namespace

void LibraryView::set_cards(std::vector<LauncherCard> cards) {
    const std::string keep = selected() ? selected()->id : std::string();
    cards_ = std::move(cards);
    rebuild_visible();
    if (!keep.empty()) select_id(keep);
}

void LibraryView::select_id(const std::string& id) {
    for (std::size_t i = 0; i < visible_.size(); ++i) {
        if (cards_[visible_[i]].id == id) {
            selection_ = i;
            ensure_visible();
            return;
        }
    }
}

const LauncherCard* LibraryView::selected() const {
    if (visible_.empty() || selection_ >= visible_.size()) return nullptr;
    return &cards_[visible_[selection_]];
}

void LibraryView::rebuild_visible() {
    visible_.clear();
    const std::string f = lower(filter_);
    for (std::size_t i = 0; i < cards_.size(); ++i) {
        const auto& c = cards_[i];
        const std::string hay = lower(c.title + " " + c.subtitle + " " + c.language + " " + c.source);
        if (f.empty() || hay.find(f) != std::string::npos) visible_.push_back(i);
    }
    std::stable_sort(visible_.begin(), visible_.end(), [&](std::size_t a, std::size_t b) {
        const auto& x = cards_[a];
        const auto& y = cards_[b];
        if (x.campaign != y.campaign) return !x.campaign;
        switch (sort_) {
        case Sort::Year: if (x.year != y.year) return x.year < y.year; break;
        case Sort::Language: if (x.language != y.language) return x.language < y.language; break;
        case Sort::Completion: if (x.completed != y.completed) return x.completed > y.completed; break;
        case Sort::Title: break;
        }
        if (x.title != y.title) return x.title < y.title;
        return x.subtitle < y.subtitle;
    });
    if (selection_ >= visible_.size()) selection_ = visible_.empty() ? 0 : visible_.size() - 1;
}

void LibraryView::layout(int width, int height) {
    scale_ = std::max(1, std::min(width / 640, height / 400));
    gap_ = 10 * scale_;
    const int header = 40 * scale_;
    const int footer = 76 * scale_;
    grid_ = {gap_ * 2, header + gap_, width - gap_ * 4, std::max(1, height - header - footer - gap_ * 2)};
    const int min_card = 120 * scale_;
    columns_ = std::max(1, (grid_.w + gap_) / (min_card + gap_));
    card_w_ = (grid_.w - gap_ * (columns_ - 1)) / columns_;
    thumb_h_ = card_w_ * 3 / 4;  // VGA 4:3 presentation of the 320x200 frame
    card_h_ = thumb_h_ + 34 * scale_;
    visible_rows_ = std::max(1, (grid_.h + gap_) / (card_h_ + gap_));
}

void LibraryView::ensure_visible() {
    if (columns_ <= 0) return;
    const int row = int(selection_) / columns_;
    if (row < scroll_rows_) scroll_rows_ = row;
    if (row >= scroll_rows_ + visible_rows_) scroll_rows_ = row - visible_rows_ + 1;
    scroll_rows_ = std::max(0, scroll_rows_);
}

int LibraryView::hit_test(float x, float y) const {
    for (std::size_t i = 0; i < visible_.size(); ++i) {
        const int row = int(i) / columns_ - scroll_rows_;
        const int col = int(i) % columns_;
        if (row < 0 || row >= visible_rows_) continue;
        const UiRect r{grid_.x + col * (card_w_ + gap_), grid_.y + row * (card_h_ + gap_), card_w_, card_h_};
        if (r.contains(int(x), int(y))) return int(i);
    }
    return -1;
}

LauncherCommand LibraryView::handle(const LauncherInput& in) {
    using K = LauncherInput::Kind;
    LauncherCommand cmd;
    if (page_ == Page::Game) return handle_game_page(in);
    const std::size_t n = visible_.size();
    auto move = [&](int delta) {
        if (n == 0) return;
        const int next = std::clamp(int(selection_) + delta, 0, int(n) - 1);
        selection_ = std::size_t(next);
        ensure_visible();
    };
    if (filter_editing_) {
        if (in.kind == K::Text) {
            filter_ += in.text;
            rebuild_visible();
            return cmd;
        }
        if (in.kind == K::Backspace) {
            if (!filter_.empty()) filter_.pop_back();
            rebuild_visible();
            return cmd;
        }
        if (in.kind == K::Confirm || in.kind == K::Back || in.kind == K::ToggleFilterEditing) {
            filter_editing_ = false;
            return cmd;
        }
    }
    switch (in.kind) {
    case K::Left: move(-1); break;
    case K::Right: move(1); break;
    case K::Up: move(-columns_); break;
    case K::Down: move(columns_); break;
    case K::PageUp: move(-columns_ * visible_rows_); break;
    case K::PageDown: move(columns_ * visible_rows_); break;
    case K::Home: move(-int(n)); break;
    case K::End: move(int(n)); break;
    case K::Confirm:
        if (const auto* c = selected(); c && c->playable) open_game_page();
        break;
    case K::Settings: cmd.kind = LauncherCommand::Kind::Settings; break;
    case K::Editor:
        if (const auto* c = selected(); c && c->playable) cmd = {LauncherCommand::Kind::Edit, c->id, {}};
        break;
    case K::Back:
        if (!filter_.empty()) {
            filter_.clear();
            rebuild_visible();
        } else {
            cmd.kind = LauncherCommand::Kind::Quit;
        }
        break;
    case K::Refresh: cmd.kind = LauncherCommand::Kind::Refresh; break;
    case K::CycleSort:
        sort_ = Sort((int(sort_) + 1) % 4);
        {
            const std::string keep = selected() ? selected()->id : std::string();
            rebuild_visible();
            select_id(keep);
        }
        break;
    case K::ToggleFilterEditing: filter_editing_ = true; break;
    case K::Motion: hover_ = hit_test(in.x, in.y); break;
    case K::Click:
    case K::DoubleClick: {
        const int hit = hit_test(in.x, in.y);
        if (hit >= 0) {
            const bool again = std::size_t(hit) == selection_;
            selection_ = std::size_t(hit);
            if ((in.kind == K::DoubleClick || again) && selected() && selected()->playable) {
                open_game_page();
            }
        }
        break;
    }
    case K::Wheel:
        scroll_rows_ = std::max(0, scroll_rows_ - int(std::round(in.y)));
        break;
    case K::Drop: cmd = {LauncherCommand::Kind::Import, {}, in.text}; break;
    default: break;
    }
    return cmd;
}

void LibraryView::draw(UiCanvas& cv, double t) {
    layout(cv.width(), cv.height());
    if (page_ == Page::Game && selected()) {
        draw_game_page(cv, t);
        return;
    }
    const int s = scale_;
    cv.vertical_gradient({0, 0, cv.width(), cv.height()}, kBgTop, kBgBottom);
    // Perspective grid floor: a nod to the road without reproducing game art.
    const int horizon = cv.height() * 3 / 5;
    for (int i = 0; i < 14; ++i) {
        const double z = std::fmod(i + t * 0.8, 14.0);
        const int y = horizon + int(std::pow(z / 14.0, 2.2) * (cv.height() - horizon));
        cv.fill({0, y, cv.width(), std::max(1, s / 2)}, rgb(0x3fd0ff, 40));
    }
    for (int i = -12; i <= 12; ++i) {
        const int x0 = cv.width() / 2 + i * cv.width() / 24;
        const int x1 = cv.width() / 2 + i * cv.width() / 4;
        for (int y = horizon; y < cv.height(); y += 2) {
            const double k = double(y - horizon) / double(cv.height() - horizon);
            cv.fill({int(x0 + (x1 - x0) * k), y, std::max(1, s / 2), 2}, rgb(0xff4fd8, 30));
        }
    }

    // Header
    cv.fill({0, 0, cv.width(), 40 * s}, rgb(0x000000, 120));
    cv.text(gap_ * 2, 8 * s, "SKYROADS", kAccent, 2 * s);
    cv.text(gap_ * 2 + UiCanvas::text_width("SKYROADS ", 2 * s), 8 * s, "DEFINITIVE", kAccent2, 2 * s);
    std::string info = visible_.size() == cards_.size()
        ? std::to_string(cards_.size()) + (cards_.size() == 1 ? " game" : " games")
        : std::to_string(visible_.size()) + " of " + std::to_string(cards_.size()) + " games";
    info += "   Sorted by " + std::string(sort_name(sort_));
    cv.text(gap_ * 2, 27 * s, info, kDim, s);
    const std::string filter_line =
        filter_editing_ ? "Search: " + filter_ + ((int(t * 2) % 2) ? "_" : " ")
                        : (filter_.empty() ? std::string("/ Search") : "Search: " + filter_);
    cv.text(cv.width() - gap_ * 2 - UiCanvas::text_width(filter_line, s), 27 * s, filter_line,
            filter_editing_ ? kText : kDim, s);

    if (visible_.empty()) {
        if (cards_.empty()) {
            cv.text(grid_.x, grid_.y + 20 * s, "Add your SkyRoads games", kText, 2 * s);
            cv.text(grid_.x, grid_.y + 44 * s,
                    "Drop a game folder or ZIP file onto this window, or copy it into:", kDim, s);
            int y = grid_.y + 60 * s;
            for (std::size_t k = 0; k < roots_.size() && k < 2; ++k) {
                cv.text_clipped(grid_.x + 16 * s, y, roots_[k], kAccent, s, grid_.w - 16 * s);
                y += 12 * s;
            }
        } else {
            cv.text(grid_.x, grid_.y + 20 * s, "No games match your search.", kText, s);
        }
    }

    for (std::size_t i = 0; i < visible_.size(); ++i) {
        const int row = int(i) / columns_ - scroll_rows_;
        const int col = int(i) % columns_;
        if (row < 0 || row >= visible_rows_) continue;
        const auto& c = cards_[visible_[i]];
        const UiRect r{grid_.x + col * (card_w_ + gap_), grid_.y + row * (card_h_ + gap_), card_w_, card_h_};
        const bool sel = i == selection_;
        cv.fill(r, int(i) == hover_ || sel ? kCardHover : kCard);
        const UiRect thumb{r.x + 2 * s, r.y + 2 * s, r.w - 4 * s, thumb_h_ - 4 * s};
        if (!c.thumbnail.empty()) {
            cv.blit_rgba(thumb, c.thumbnail, 320, 200);
            if (!c.playable) cv.fill(thumb, rgb(0x000000, 150));
        } else {
            cv.vertical_gradient(thumb, rgb(0x20245a), rgb(0x0a0c22));
            cv.text(thumb.x + 8 * s, thumb.y + thumb.h / 2 - 4 * s, c.campaign ? "Campaign" : "No preview", kDim, s);
        }
        cv.text_clipped(r.x + 6 * s, r.y + thumb_h_ + 2 * s, c.title, kText, s, r.w - 12 * s);
        // Details in a smaller face so they fit narrow cards.
        const int ds = std::max(1, s - 1);
        cv.text_clipped(r.x + 6 * s, r.y + thumb_h_ + 13 * s, c.subtitle, kDim, ds, r.w - 12 * s);
                const std::string stats = c.playable
            ? std::to_string(c.completed) + " of " + std::to_string(c.roads) + " roads finished"
            : std::string();
        const std::string badge = compat_badge(c.compatibility);
        int bw = 0;
        if (!badge.empty()) {
            bw = UiCanvas::text_width(badge, s) + 6 * s;
            bw = UiCanvas::text_width(badge, ds) + 6 * s;
            cv.fill({r.x + r.w - bw - 6 * s, r.y + thumb_h_ + 21 * s, bw, 10 * s}, rgb(0x000000, 140));
            cv.text(r.x + r.w - bw - 3 * s, r.y + thumb_h_ + 23 * s, badge, compat_color(c.compatibility), ds);
        }
        cv.text_clipped(r.x + 6 * s, r.y + thumb_h_ + 23 * s, stats, kDim, ds, r.w - bw - 16 * s);
        if (sel) {
            const double pulse = 0.5 + 0.5 * std::sin(t * 4.0);
            cv.frame(r, rgb(0x3fd0ff, std::uint8_t(150 + 105 * pulse)), 2 * s);
        }
    }

    // Detail panel
    const UiRect panel{gap_ * 2, cv.height() - 76 * s + gap_ / 2, cv.width() - gap_ * 4, 66 * s};
    cv.fill(panel, kPanel);
    if (const auto* c = selected()) {
        cv.text_clipped(panel.x + 8 * s, panel.y + 6 * s, c->title, kText, s, panel.w / 2 - 16 * s);
        cv.text_clipped(panel.x + 8 * s, panel.y + 17 * s, c->subtitle, kDim, s, panel.w - 16 * s);
        std::string line;
        if (c->compatibility == "incomplete") {
            line = "Some game files are missing, so this copy can't be played.";
        } else if (c->compatibility == "compatible") {
            line = "This version isn't in our list of known editions. It plays with the standard rules.";
        } else if (c->playable) {
            line = std::to_string(c->roads) + " roads, " + std::to_string(c->completed) + " finished";
        }
        cv.text_clipped(panel.x + 8 * s, panel.y + 30 * s, line,
                        c->compatibility == "incomplete" ? kBad : c->compatibility == "compatible" ? kWarn : kDim,
                        s, panel.w - 16 * s);
    }
    const std::string hints = "Enter Open  E Editor  S Settings  / Search  Esc Quit";
    cv.text_clipped(panel.x + 8 * s, panel.y + panel.h - 11 * s, hints, kAccent, s, panel.w - 16 * s);
    if (!status_.empty()) {
        cv.text_clipped(panel.x + panel.w / 2, panel.y + 6 * s, status_, kGood, s, panel.w / 2 - 8 * s);
    }
}

} // namespace skyroads

namespace skyroads {

void LibraryView::open_game_page() {
    page_ = Page::Game;
    road_cursor_ = 0;
}

int LibraryView::road_hit(float x, float y) const {
    for (std::size_t i = 0; i < road_rects_.size(); ++i) {
        if (road_rects_[i].contains(int(x), int(y))) return int(i);
    }
    return -1;
}

LauncherCommand LibraryView::handle_game_page(const LauncherInput& in) {
    using K = LauncherInput::Kind;
    LauncherCommand cmd;
    const LauncherCard* c = selected();
    if (c == nullptr) {
        page_ = Page::Grid;
        return cmd;
    }
    const int roads = int(c->road_list.size());
    auto road_ok = [&](int r) {
        return r == 0 || (r >= 1 && r <= roads && c->road_list[std::size_t(r - 1)].present);
    };
    auto launch = [&](int r) {
        if (road_ok(r)) cmd = {LauncherCommand::Kind::Launch, c->id, {}, std::size_t(r)};
    };
    // Item 0 is "play from the intro"; roads form 10 rows (worlds) x 3.
    switch (in.kind) {
    case K::Back: page_ = Page::Grid; break;
    case K::Left:
        if (road_cursor_ > 1 && (road_cursor_ - 1) % 3 != 0) --road_cursor_;
        break;
    case K::Right:
        if (road_cursor_ == 0) road_cursor_ = 1;
        else if ((road_cursor_ - 1) % 3 != 2 && road_cursor_ < roads) ++road_cursor_;
        break;
    case K::Up:
        if (road_cursor_ > 3) road_cursor_ -= 3;
        else road_cursor_ = 0;
        break;
    case K::Down:
        if (road_cursor_ == 0) road_cursor_ = 1;
        else if (road_cursor_ + 3 <= roads) road_cursor_ += 3;
        break;
    case K::Confirm: launch(road_cursor_); break;
    case K::Editor: cmd = {LauncherCommand::Kind::Edit, c->id, {}, 0}; break;
    case K::Settings: cmd.kind = LauncherCommand::Kind::Settings; break;
    case K::Watch:
        if (watch_available_ && road_ok(road_cursor_)) {
            cmd = {LauncherCommand::Kind::Watch, c->id, {}, std::size_t(road_cursor_)};
        }
        break;
    case K::Motion: hover_road_ = road_hit(in.x, in.y); break;
    case K::Click: {
        // A click selects (and previews); a double click or Enter plays.
        const int hit = road_hit(in.x, in.y);
        if (hit >= 0) road_cursor_ = hit;
        break;
    }
    case K::DoubleClick: {
        const int hit = road_hit(in.x, in.y);
        if (hit >= 0) {
            road_cursor_ = hit;
            launch(hit);
        }
        break;
    }
    default: break;
    }
    return cmd;
}

bool LibraryView::road_preview(std::size_t& road, UiRect& rect) const {
    if (page_ != Page::Game || road_cursor_ <= 0 || selected() == nullptr) return false;
    const auto& list = selected()->road_list;
    if (std::size_t(road_cursor_) > list.size() || !list[std::size_t(road_cursor_ - 1)].present) return false;
    road = std::size_t(road_cursor_);
    rect = preview_rect_;
    return rect.w > 0 && rect.h > 0;
}

void LibraryView::draw_game_page(UiCanvas& cv, double t) {
    const LauncherCard& c = *selected();
    const int s = scale_;
    const Rgba text = rgb(0xf2f2ff), dim = rgb(0x9ea3d6), accent = rgb(0x3fd0ff),
               good = rgb(0x6fff9a), warn = rgb(0xffc24f);
    cv.vertical_gradient({0, 0, cv.width(), cv.height()}, rgb(0x05061a), rgb(0x1a0b2e));
    cv.fill({0, 0, cv.width(), 40 * s}, rgb(0x000000, 120));
    cv.text_clipped(gap_ * 2, 8 * s, c.title, accent, 2 * s, cv.width() - gap_ * 4);
    cv.text_clipped(gap_ * 2, 27 * s, c.subtitle, dim, s, cv.width() - gap_ * 4);

    const int top = 40 * s + gap_;
    const int left_w = std::max(200 * s, cv.width() * 42 / 100);
    // Preview: the shell draws a live 3D fly-through of the selected road
    // here; with "play from the intro" selected it shows the title screen.
    preview_rect_ = {gap_ * 2, top, left_w - gap_ * 2, (left_w - gap_ * 2) * 9 / 16};
    cv.fill(preview_rect_, rgb(0x000000));
    if (road_cursor_ == 0 || c.road_list.empty()) {
        const int tw = preview_rect_.h * 4 / 3;
        const UiRect thumb{preview_rect_.x + (preview_rect_.w - tw) / 2, preview_rect_.y, tw, preview_rect_.h};
        if (!c.thumbnail.empty()) cv.blit_rgba(thumb, c.thumbnail, 320, 200);
    }
    cv.frame(preview_rect_, rgb(0x3fd0ff, 140), std::max(1, s / 2));

    int y = preview_rect_.y + preview_rect_.h + 8 * s;
    if (road_cursor_ > 0 && std::size_t(road_cursor_) <= c.road_list.size()) {
        const LauncherRoad& r = c.road_list[std::size_t(road_cursor_ - 1)];
        const int world = (road_cursor_ - 1) / 3;
        // World name from the edition's own road-select art.
        if (!c.road_select_art.empty()) {
            const UiRect name{preview_rect_.x, y, 160 * s, 11 * s};
            cv.blit_rgba_region(name, c.road_select_art, 320, 200,
                                (world / 5) * 160, (world % 5) * 39, 160, 11);
            y += 13 * s;
        }
        cv.text(preview_rect_.x, y, "Road " + std::to_string(road_cursor_), text, 2 * s);
        y += 20 * s;
        cv.text(preview_rect_.x, y,
                r.best_ticks ? "Best time  " + RoadStats::format_ticks(r.best_ticks) : std::string("No best time yet"),
                r.best_ticks ? good : dim, s);
        y += 11 * s;
        if (r.finished) {
            cv.text(preview_rect_.x, y,
                    "Finished " + std::to_string(r.finished) + (r.finished == 1 ? " time" : " times"), dim, s);
            y += 11 * s;
        }
    } else {
        std::uint32_t finished = 0, present = 0;
        for (const auto& r : c.road_list) {
            present += r.present ? 1u : 0u;
            finished += r.finished > 0 ? 1u : 0u;
        }
        cv.text(preview_rect_.x, y, "The original game", text, 2 * s);
        y += 20 * s;
        cv.text(preview_rect_.x, y, "Intro, menus and road select as in 1993.", dim, s);
        y += 11 * s;
        cv.text(preview_rect_.x, y,
                std::to_string(finished) + " of " + std::to_string(present) + " roads finished", dim, s);
    }

    // Road grid grouped by world, labelled with the original road-select
    // art (world thumbnail and name) of this edition.
    road_rects_.assign(c.road_list.size() + 1, UiRect{});
    const int gx = left_w + gap_;
    const int gw = cv.width() - gx - gap_ * 2;
    const int foot = 14 * s;
    const UiRect intro{gx, top, gw, 16 * s};
    road_rects_[0] = intro;
    cv.fill(intro, road_cursor_ == 0 ? rgb(0x2a2f74) : hover_road_ == 0 ? rgb(0x24286a) : rgb(0x1d2050));
    cv.text_clipped(intro.x + 8 * s, intro.y + 4 * s, "Play the original game", text, s, intro.w - 16 * s);
    const int worlds = int((c.road_list.size() + 2) / 3);
    const int grid_top = intro.y + intro.h + 4 * s;
    const int row_h = std::max(18 * s, (cv.height() - grid_top - foot - gap_) / std::max(1, worlds));
    const int thumb_h = row_h - 3 * s;
    const int thumb_w = c.road_select_art.empty() ? 0 : thumb_h * 52 * 6 / (28 * 5);
    const int name_h = std::min(11 * s, std::max(0, row_h / 2 - 2 * s));
    for (int w = 0; w < worlds; ++w) {
        const int ry = grid_top + w * row_h;
        const int art_x = (w / 5) * 160, art_y = (w % 5) * 39;
        if (thumb_w > 0) {
            cv.blit_rgba_region({gx, ry, thumb_w, thumb_h}, c.road_select_art, 320, 200,
                                art_x + 8, art_y + 11, 52, 28);
            const int name_w = std::min(gw - thumb_w - 6 * s, name_h * 160 / 11);
            cv.blit_rgba_region({gx + thumb_w + 4 * s, ry, name_w, name_h}, c.road_select_art, 320, 200,
                                art_x, art_y, 160, 11);
        } else {
            cv.text(gx, ry + 2 * s, "World " + std::to_string(w + 1), accent, s);
        }
        const int cells_x = gx + thumb_w + 4 * s;
        const int cell_y = ry + (thumb_w > 0 ? name_h + s : 11 * s);
        const int cell_h = std::max(9 * s, ry + thumb_h - cell_y);
        const int cell_w = (gx + gw - cells_x - 2 * 3 * s) / 3;
        for (int k = 0; k < 3; ++k) {
            const std::size_t i = std::size_t(w * 3 + k);
            if (i >= c.road_list.size()) break;
            const LauncherRoad& r = c.road_list[i];
            const UiRect cell{cells_x + k * (cell_w + 3 * s), cell_y, cell_w, cell_h};
            road_rects_[i + 1] = cell;
            const bool sel = int(i) + 1 == road_cursor_;
            const bool hov = int(i) + 1 == hover_road_;
            cv.fill(cell, !r.present ? rgb(0x0c0d22) : sel ? rgb(0x2a2f74) : hov ? rgb(0x24286a) : rgb(0x1d2050));
            const Rgba status = !r.present ? dim : r.finished ? good : r.attempts ? warn : dim;
            cv.fill({cell.x, cell.y, 3 * s, cell.h}, status);
            std::string label = std::to_string(i + 1);
            if (!r.present) label += "  -";
            else if (r.best_ticks) label += "  " + RoadStats::format_ticks(r.best_ticks);
            else if (r.finished) label += "  x" + std::to_string(r.finished);
            cv.text_clipped(cell.x + 6 * s, cell.y + (cell.h - 8 * s) / 2, label,
                            !r.present ? dim : r.best_ticks ? good : text, s, cell.w - 8 * s);
            if (sel) {
                const double pulse = 0.5 + 0.5 * std::sin(t * 4.0);
                cv.frame(cell, rgb(0x3fd0ff, std::uint8_t(150 + 105 * pulse)), std::max(1, s));
            }
        }
    }
    if (road_cursor_ == 0) {
        const double pulse = 0.5 + 0.5 * std::sin(t * 4.0);
        cv.frame(intro, rgb(0x3fd0ff, std::uint8_t(150 + 105 * pulse)), std::max(1, s));
    }
    cv.text_clipped(gx, cv.height() - foot,
                    watch_available_ && road_cursor_ > 0
                        ? "Enter Play  R Watch  E Edit  S Settings  Esc Back"
                        : "Enter Play  E Edit  S Settings  Esc Back",
                    accent, s, gw);
}

} // namespace skyroads
