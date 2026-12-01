#include "library_view.hpp"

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

Rgba compat_color(const std::string& c) {
    if (c == "verified") return kGood;
    if (c == "known") return kAccent;
    if (c == "compatible") return kWarn;
    return kBad;
}

const char* sort_name(LibraryView::Sort s) {
    switch (s) {
    case LibraryView::Sort::Title: return "title";
    case LibraryView::Sort::Year: return "year";
    case LibraryView::Sort::Language: return "language";
    case LibraryView::Sort::Completion: return "completion";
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
        if (const auto* c = selected(); c && c->playable) cmd = {LauncherCommand::Kind::Launch, c->id, {}};
        break;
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
                cmd = {LauncherCommand::Kind::Launch, selected()->id, {}};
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
    std::string info = std::to_string(visible_.size()) + " of " + std::to_string(cards_.size()) +
                       " games  |  sort: " + sort_name(sort_);
    cv.text(gap_ * 2, 27 * s, info, kDim, s);
    const std::string filter_line =
        filter_editing_ ? "filter: " + filter_ + ((int(t * 2) % 2) ? "_" : " ")
                        : (filter_.empty() ? std::string("/ to filter") : "filter: " + filter_);
    cv.text(cv.width() - gap_ * 2 - UiCanvas::text_width(filter_line, s), 27 * s, filter_line,
            filter_editing_ ? kText : kDim, s);

    if (visible_.empty()) {
        const std::string msg = cards_.empty()
            ? "No games found. Drop a SkyRoads folder or ZIP here, or place it in:"
            : "No games match the filter.";
        cv.text(grid_.x, grid_.y + 20 * s, msg, kText, s);
        int y = grid_.y + 36 * s;
        for (const auto& r : roots_) {
            cv.text_clipped(grid_.x + 16 * s, y, r, kAccent, s, grid_.w - 16 * s);
            y += 12 * s;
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
            cv.text(thumb.x + 8 * s, thumb.y + thumb.h / 2 - 4 * s, c.campaign ? "CAMPAIGN" : "NO PREVIEW", kDim, s);
        }
        cv.text_clipped(r.x + 6 * s, r.y + thumb_h_ + 2 * s, c.title, kText, s, r.w - 12 * s);
        cv.text_clipped(r.x + 6 * s, r.y + thumb_h_ + 12 * s, c.subtitle, kDim, s, r.w - 12 * s);
        std::string stats = std::to_string(c.roads) + " roads";
        if (c.playable) stats += " " + std::to_string(c.completed) + " done";
        
        const Rgba cc = compat_color(c.compatibility);
        const int bw = UiCanvas::text_width(c.compatibility, s) + 6 * s;
        cv.fill({r.x + r.w - bw - 6 * s, r.y + thumb_h_ + 21 * s, bw, 10 * s}, rgb(0x000000, 140));
        cv.text(r.x + r.w - bw - 3 * s, r.y + thumb_h_ + 22 * s, c.compatibility, cc, s);
        cv.text_clipped(r.x + 6 * s, r.y + thumb_h_ + 22 * s, stats, kDim, s, r.w - bw - 16 * s);
        if (sel) {
            const double pulse = 0.5 + 0.5 * std::sin(t * 4.0);
            cv.frame(r, rgb(0x3fd0ff, std::uint8_t(150 + 105 * pulse)), 2 * s);
        }
    }

    // Detail panel
    const UiRect panel{gap_ * 2, cv.height() - 76 * s + gap_ / 2, cv.width() - gap_ * 4, 66 * s};
    cv.fill(panel, kPanel);
    if (const auto* c = selected()) {
        cv.text_clipped(panel.x + 8 * s, panel.y + 6 * s, c->title + " - " + c->subtitle, kText, s, panel.w - 16 * s);
        cv.text_clipped(panel.x + 8 * s, panel.y + 17 * s, c->source, kDim, s, panel.w - 16 * s);
        int y = panel.y + 28 * s;
        for (std::size_t k = 0; k < c->notes.size() && k < 2; ++k) {
            cv.text_clipped(panel.x + 8 * s, y, "* " + c->notes[k], kWarn, s, panel.w - 16 * s);
            y += 10 * s;
        }
    }
    const std::string hints = "ENTER play  E edit  F5 rescan  TAB sort  / filter  ESC quit  drop to import";
    cv.text_clipped(panel.x + 8 * s, panel.y + panel.h - 11 * s, hints, kAccent, s, panel.w - 16 * s);
    if (!status_.empty()) {
        cv.text_clipped(panel.x + panel.w / 2, panel.y + 6 * s, status_, kGood, s, panel.w / 2 - 8 * s);
    }
}

} // namespace skyroads
