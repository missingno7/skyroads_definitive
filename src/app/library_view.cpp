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
const Rgba kRowSel = rgb(0x2a2f74);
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

// A pack without a game to play it with: the one wording for it, and the
// part of it a card's line has room for.
const char* const kNeedsGame = "Needs a SkyRoads game in your library";
const char* const kNeedsGameShort = "Needs a SkyRoads game";

// Recognized editions need no badge; only unusual states are shown.
// The last line of a card: how much of it is finished. `brief`: for a card
// narrower than the line ("12 of 30 finished").
std::string card_stats(const LauncherCard& c, bool brief = false) {
    if (c.playable) {
        const char* unit = brief ? "" : c.pack ? (c.roads == 1 ? " map" : " maps") : (c.roads == 1 ? " road" : " roads");
        return std::to_string(c.completed) + " of " + std::to_string(c.roads) + unit + " finished";
    }
    return !c.pack ? "" : brief ? "Needs a game" : kNeedsGameShort;
}

const char* compat_badge(Compatibility c) {
    switch (c) {
    case Compatibility::Compatible: return "Unknown version";
    case Compatibility::Incomplete: return "Files missing";
    case Compatibility::Verified:
    case Compatibility::Known: break;
    }
    return "";
}

Rgba compat_color(Compatibility c) {
    return c == Compatibility::Compatible ? kWarn : kBad;
}

const char* sort_name(LibraryView::Sort s) {
    switch (s) {
    case LibraryView::Sort::Title: return "title";
    case LibraryView::Sort::Year: return "year";
    case LibraryView::Sort::Language: return "language";
    case LibraryView::Sort::Completion: return "finished";
    }
    return "";
}

void pulse_frame(UiCanvas& cv, UiRect r, double t, int thickness) {
    const double pulse = 0.5 + 0.5 * std::sin(t * 4.0);
    cv.frame(r, rgb(0x3fd0ff, std::uint8_t(150 + 105 * pulse)), thickness);
}

std::string plural(std::size_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}
} // namespace

// ------------------------------------------------------------------ cards

void LibraryView::set_cards(std::vector<LauncherCard> cards) {
    const std::string keep = selected() ? selected()->id : std::string();
    cards_ = std::move(cards);
    rebuild_visible();
    if (!keep.empty()) select_id(keep);
    if (page_ != Page::Grid && selected() == nullptr) page_ = Page::Grid;
    if (page_ == Page::Pack && selected()) {
        const int n = int(selected()->maps.size());
        road_cursor_ = std::clamp(road_cursor_, n ? 1 : 0, n);
    }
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
        if (x.pack != y.pack) return !x.pack;
        switch (sort_) {
        case Sort::Year: if (x.year != y.year) return x.year < y.year; break;
        case Sort::Language: if (x.language != y.language) return x.language < y.language; break;
        case Sort::Completion: if (x.completed != y.completed) return x.completed > y.completed; break;
        case Sort::Title: break;
        }
        if (x.title != y.title) return x.title < y.title;
        return x.subtitle < y.subtitle;
    });
    const std::size_t items = grid_items();
    if (selection_ >= items) selection_ = items ? items - 1 : 0;
}

void LibraryView::layout(int width, int height) {
    // With touch (a phone held at arm's length) the layout plans for 360
    // units of height instead of 400: one whole step larger on a 1080-pixel
    // screen, so text stays readable and the pixel font sharp.
    scale_ = touch_ ? std::max(1, std::min(width / 600, height / 360))
                    : std::max(1, std::min(width / 640, height / 400));
    gap_ = 10 * scale_;
    const int header = 40 * scale_;
    const int footer = 76 * scale_ - 11 * scale_ + footer_row();
    grid_ = {gap_ * 2, header + gap_, width - gap_ * 4, std::max(1, height - header - footer - gap_ * 2)};
    // Cards are at least as wide as their one-line stats need.
    const int ds = std::max(1, scale_ - 1);
    int min_card = 120 * scale_;
    for (const std::size_t k : visible_) {
        min_card = std::max(min_card, UiCanvas::text_width(card_stats(cards_[k]), ds) + 12 * scale_);
    }
    min_card = std::min(min_card, grid_.w);
    columns_ = std::max(1, (grid_.w + gap_) / (min_card + gap_));
    // Titles and details wrap to a second line rather than being cut; every
    // card gets the lines the longest one needs.
    // The picture is shown 4:3 (as on a VGA monitor) or, when that leaves
    // room for only one row, 8:5 (square pixels).
    bool flat = false;
    auto size_cards = [&]() {
        card_w_ = (grid_.w - gap_ * (columns_ - 1)) / columns_;
        thumb_h_ = flat ? card_w_ * 5 / 8 : card_w_ * 3 / 4;
        const int text_w = card_w_ - 12 * scale_;
        title_lines_ = 1;
        detail_lines_ = 1;
        for (const std::size_t k : visible_) {
            const LauncherCard& c = cards_[k];
            title_lines_ = std::max(title_lines_, std::min(2, int(UiCanvas::wrap(c.title, scale_, text_w).size())));
            detail_lines_ =
                std::max(detail_lines_, std::min(2, int(UiCanvas::wrap(c.subtitle, ds, text_w).size())));
        }
        card_h_ = thumb_h_ + 34 * scale_ + (title_lines_ - 1) * 11 * scale_ + (detail_lines_ - 1) * 10 * ds;
        visible_rows_ = std::max(1, (grid_.h + gap_) / (card_h_ + gap_));
    };
    size_cards();
    if (visible_rows_ < 2) {
        flat = true;
        size_cards();
    }
    // Wide windows: smaller cards rather than a single row, so games and
    // packs are both in view (cards stay readable).
    while (visible_rows_ < 2 && columns_ < 8) {
        const int next_w = (grid_.w - gap_ * columns_) / (columns_ + 1);
        if (next_w < std::max(96 * scale_, min_card * 4 / 5)) break;
        ++columns_;
        size_cards();
    }
}

void LibraryView::ensure_visible() {
    if (columns_ <= 0) return;
    const int top = int(selection_) / columns_ * row_pitch();
    if (top < scroll_y_) scroll_y_ = top;
    if (top + card_h_ > scroll_y_ + grid_.h) scroll_y_ = top + card_h_ - grid_.h;
    scroll_grid_by(0);
}

void LibraryView::scroll_grid_by(int pixels) {
    const int rows = columns_ > 0 ? (int(grid_items()) + columns_ - 1) / columns_ : 0;
    const int content = rows > 0 ? rows * row_pitch() - gap_ : 0;
    scroll_y_ = std::clamp(scroll_y_ + pixels, 0, std::max(0, content - grid_.h));
}

int LibraryView::hit_test(float x, float y) const {
    if (!grid_.contains(int(x), int(y))) return -1;  // rows scrolled under the header or footer
    for (std::size_t i = 0; i < grid_items(); ++i) {
        const int row = int(i) / columns_;
        const int col = int(i) % columns_;
        const UiRect r{grid_.x + col * (card_w_ + gap_), grid_.y + row * row_pitch() - scroll_y_, card_w_,
                       card_h_};
        if (r.contains(int(x), int(y))) return int(i);
    }
    return -1;
}

void LibraryView::open_page(std::size_t road) {
    const LauncherCard* c = selected();
    if (c == nullptr) return;
    marks_.clear();
    hover_road_ = -1;
    if (c->pack) {
        page_ = Page::Pack;
        map_scroll_ = 0;
        road_cursor_ = c->maps.empty() ? 0 : int(std::clamp<std::size_t>(road, 1, c->maps.size()));
    } else {
        page_ = Page::Game;
        road_cursor_ = int(std::min<std::size_t>(road, c->road_list.size()));
    }
}

int LibraryView::road_hit(float x, float y) const {
    for (std::size_t i = 0; i < road_rects_.size(); ++i) {
        if (road_rects_[i].w > 0 && road_rects_[i].contains(int(x), int(y))) return int(i);
    }
    if (touch_) {
        // A finger may land just above a thin cell (on its world's name): each
        // cell answers for a touch target's height above its bottom edge.
        for (std::size_t i = 0; i < road_rects_.size(); ++i) {
            const UiRect& r = road_rects_[i];
            const int h = std::max(r.h, touch_target_);
            if (r.w > 0 && UiRect{r.x, r.y + r.h - h, r.w, h}.contains(int(x), int(y))) return int(i);
        }
    }
    return -1;
}

std::vector<std::size_t> LibraryView::marked_or_cursor() const {
    if (!marks_.empty()) return {marks_.begin(), marks_.end()};
    if (road_cursor_ > 0) return {std::size_t(road_cursor_)};
    return {};
}

// ------------------------------------------------------------------ modals

void LibraryView::open_menu(std::string title, std::vector<Modal::Option> options, std::string message) {
    modal_ = {};
    modal_.kind = Modal::Kind::Menu;
    modal_.title = std::move(title);
    modal_.message = std::move(message);
    modal_.options = std::move(options);
}

void LibraryView::show_runs(const std::string& id, std::size_t road, std::string title,
                            std::vector<LauncherRun> runs, std::size_t cursor) {
    auto command = [id, road](RunAction a, const std::string& path, std::string text = {}) {
        LauncherCommand cmd(LauncherCommand::Kind::Run, id, path, road);
        cmd.run_action = a;
        cmd.text = std::move(text);
        return cmd;
    };
    std::vector<Modal::Option> o;
    for (std::size_t at = 0; at < runs.size(); ++at) {
        const LauncherRun& run = runs[at];
        o.push_back({run.label, [this, command, run, title, id, road, runs, at] {
                         std::vector<Modal::Option> items;
                         if (run.watchable) {
                             items.push_back({"Watch", [command, run] { return command(RunAction::Watch, run.path); }});
                             items.push_back({"Race against it", [command, run] {
                                                  return command(RunAction::Race, run.path);
                                              }});
                         }
                         if (!run.saved) {
                             items.push_back({"Save replay", [command, run] { return command(RunAction::Keep, run.path); }});
                         } else {
                             items.push_back({"Rename...", [this, command, run] {
                                                  open_prompt("Replay name", run.name,
                                                              [command, run](const std::string& t) {
                                                                  return command(RunAction::Rename, run.path, t);
                                                              });
                                                  return LauncherCommand{};
                                              }});
                         }
                         items.push_back({"Delete...", [this, command, run] {
                                              std::vector<Modal::Option> confirm;
                                              confirm.push_back({"Delete", [command, run] {
                                                                     return command(RunAction::Delete, run.path);
                                                                 }});
                                              confirm.push_back({"Cancel", [] { return LauncherCommand{}; }});
                                              open_menu("Delete this replay?", std::move(confirm),
                                                        run.label + "  " + run.detail);
                                              return LauncherCommand{};
                                          }});
                         items.push_back({"Back", [this, id, road, title, runs, at] {
                                              show_runs(id, road, title, runs, at);
                                              return LauncherCommand{};
                                          }});
                         open_menu(run.label, std::move(items),
                                   run.watchable ? run.detail : "From an older version - can't be watched");
                         return LauncherCommand{};
                     }, run.detail});
    }
    const std::size_t count = runs.size();
    open_menu(std::move(title), std::move(o),
              count ? std::to_string(count) + (count == 1 ? " replay" : " replays") : "No replays yet");
    modal_.cursor = count ? std::min(cursor, count - 1) : 0;
}

void LibraryView::open_prompt(std::string title, std::string text,
                              std::function<LauncherCommand(const std::string&)> done) {
    modal_ = {};
    modal_.kind = Modal::Kind::Text;
    modal_.title = std::move(title);
    modal_.text = std::move(text);
    modal_.done = std::move(done);
}

LauncherCommand LibraryView::handle_modal(const LauncherInput& in) {
    using K = LauncherInput::Kind;
    LauncherCommand cmd;
    Modal& m = modal_;
    if (m.kind == Modal::Kind::Text) {
        switch (in.kind) {
        case K::Text: m.text += UiCanvas::typed(in.text); break;
        case K::Backspace: UiCanvas::erase_last(m.text); break;
        case K::Confirm: {
            auto done = std::move(m.done);
            const std::string text = m.text;
            modal_ = {};
            if (done) cmd = done(text);
            break;
        }
        case K::Back: modal_ = {}; break;
        case K::Click:
            if (m.ok.contains(int(in.x), int(in.y))) return handle_modal(LauncherInput{K::Confirm});
            if (m.cancel.contains(int(in.x), int(in.y)) || !m.frame.contains(int(in.x), int(in.y))) modal_ = {};
            break;
        default: break;
        }
        return cmd;
    }
    const std::size_t n = m.options.size();
    auto choose = [&](std::size_t i) {
        if (i >= n) return;
        auto fn = m.options[i].choose;
        modal_ = {};
        if (fn) cmd = fn();
    };
    const std::size_t page = std::max<std::size_t>(1, m.page);
    switch (in.kind) {
    case K::Up: if (n) m.cursor = (m.cursor + n - 1) % n; break;
    case K::Down: if (n) m.cursor = (m.cursor + 1) % n; break;
    case K::PageUp: m.cursor = m.cursor > page ? m.cursor - page : 0; break;
    case K::PageDown: if (n) m.cursor = std::min(n - 1, m.cursor + page); break;
    case K::Home: m.cursor = 0; break;
    case K::End: if (n) m.cursor = n - 1; break;
    case K::Wheel:
        // Scrolls the list; the cursor stays on a visible row.
        if (n > page) {
            const std::size_t last = n - page;
            if (in.y > 0) m.first = m.first > 3 ? m.first - 3 : 0;
            if (in.y < 0) m.first = std::min(last, m.first + 3);
            m.cursor = std::clamp(m.cursor, m.first, m.first + page - 1);
        }
        break;
    case K::Scroll:
        // A finger drags the list a row at a time (rows are touch-sized).
        if (n > page) {
            modal_scroll_rest_ -= in.y;
            const int rows = int(modal_scroll_rest_ / float(std::max(1, modal_row_h_)));
            modal_scroll_rest_ -= float(rows * modal_row_h_);
            const int first = std::clamp(int(m.first) + rows, 0, int(n - page));
            m.first = std::size_t(first);
            m.cursor = std::clamp(m.cursor, m.first, m.first + page - 1);
        }
        break;
    case K::Confirm: choose(m.cursor); break;
    case K::Back: modal_ = {}; break;
    case K::Motion:
        for (std::size_t i = 0; i < m.rects.size(); ++i) {
            if (m.rects[i].contains(int(in.x), int(in.y))) m.cursor = i;
        }
        break;
    case K::Click:
    case K::DoubleClick: {
        bool hit = false;
        for (std::size_t i = 0; i < m.rects.size(); ++i) {
            if (m.rects[i].contains(int(in.x), int(in.y))) {
                choose(i);
                hit = true;
                break;
            }
        }
        if (!hit && !m.frame.contains(int(in.x), int(in.y))) modal_ = {};
        break;
    }
    default: break;
    }
    return cmd;
}

void LibraryView::open_copy_menu(const LauncherCard& source, std::vector<std::size_t> roads) {
    if (roads.empty()) return;
    const std::string id = source.id;
    // A game's roads, a pack's maps.
    const std::string what = roads.size() == 1 ? (source.pack ? "this map" : "this road")
                             : source.pack     ? plural(roads.size(), "map", "maps")
                                               : plural(roads.size(), "road", "roads");
    std::vector<Modal::Option> options;
    for (const auto& c : cards_) {
        if (!c.own_pack || c.id == id) continue;
        const std::string target = c.id;
        options.push_back({c.title, [id, roads, target] {
                               LauncherCommand cmd(LauncherCommand::Kind::CopyMaps, id, target);
                               cmd.roads = roads;
                               return cmd;
                           }});
    }
    options.push_back({"New pack...", [this, id, roads] {
                           open_prompt("Pack name", "", [id, roads](const std::string& name) {
                               LauncherCommand cmd(LauncherCommand::Kind::CopyMaps, id, {});
                               cmd.roads = roads;
                               cmd.text = name;
                               return cmd;
                           });
                           return LauncherCommand{};
                       }});
    open_menu("Copy " + what + " to", std::move(options));
}

void LibraryView::open_map_menu() {
    const LauncherCard* c = selected();
    if (c == nullptr || road_cursor_ < 1 || std::size_t(road_cursor_) > c->maps.size()) return;
    const std::string id = c->id;
    const std::size_t road = std::size_t(road_cursor_);
    const LauncherMap& map = c->maps[road - 1];
    auto action = [id, road](PackAction a, std::string text = {}, int value = 0) {
        LauncherCommand cmd(LauncherCommand::Kind::Pack, id, {}, road);
        cmd.action = a;
        cmd.text = std::move(text);
        cmd.value = value;
        return cmd;
    };
    std::vector<Modal::Option> o;
    o.push_back({"Play", [id, road] { return LauncherCommand(LauncherCommand::Kind::Launch, id, {}, road); }});
    if (map.stats.ghost) {
        o.push_back({"Watch best replay", [id, road] { return LauncherCommand(LauncherCommand::Kind::Watch, id, {}, road); }});
    }
    o.push_back({"Replays...", [id, road] { return LauncherCommand(LauncherCommand::Kind::Runs, id, {}, road); }});
    if (!c->own_pack) {
        o.push_back({"Copy to a pack...", [this, road] {
                         if (const LauncherCard* s = selected()) open_copy_menu(*s, {road});
                         return LauncherCommand{};
                     }});
        open_menu(map.name, std::move(o));
        return;
    }
    o.push_back({"Edit", [id, road] { return LauncherCommand(LauncherCommand::Kind::Edit, id, {}, road); }});
    o.push_back({"Rename...", [this, action, name = map.name] {
                     open_prompt("Map name", name, [action](const std::string& t) {
                         return action(PackAction::RenameMap, t);
                     });
                     return LauncherCommand{};
                 }});
    o.push_back({"Background...", [this] {
                     open_background_chooser();
                     return LauncherCommand{};
                 }});
    o.push_back({"Section heading...", [this, action, section = map.section] {
                     open_prompt("Section heading", section,
                                 [action](const std::string& t) { return action(PackAction::SetSection, t); });
                     return LauncherCommand{};
                 }});
    o.push_back({"Duplicate", [action] { return action(PackAction::DuplicateMap); }});
    if (road > 1) o.push_back({"Move up", [action] { return action(PackAction::MoveUp); }});
    if (road < c->maps.size()) o.push_back({"Move down", [action] { return action(PackAction::MoveDown); }});
    o.push_back({"Copy to a pack...", [this, road] {
                     if (const LauncherCard* s = selected()) open_copy_menu(*s, {road});
                     return LauncherCommand{};
                 }});
    o.push_back({"Delete map...", [this, action, name = map.name] {
                     open_menu("Delete " + name + "?",
                               {{"Delete", [action] { return action(PackAction::RemoveMap); }},
                                {"Cancel", [] { return LauncherCommand{}; }}},
                               "Its times and replays are kept");
                     modal_.cursor = 1;
                     return LauncherCommand{};
                 }});
    open_menu(map.name, std::move(o));
}

void LibraryView::open_pack_menu() {
    const LauncherCard* c = selected();
    if (c == nullptr || !c->pack) return;
    const std::string id = c->id;
    auto action = [id](PackAction a, std::string text = {}) {
        LauncherCommand cmd(LauncherCommand::Kind::Pack, id, {}, 0);
        cmd.action = a;
        cmd.text = std::move(text);
        return cmd;
    };
    std::vector<Modal::Option> o;
    if (c->own_pack) {
        auto text_field = [this, action](const char* title, std::string value, PackAction a) {
            return [this, action, title, value, a] {
                open_prompt(title, value, [action, a](const std::string& t) { return action(a, t); });
                return LauncherCommand{};
            };
        };
        // The pack page's N and C keys, for a pointer or a finger.
        if (page_ == Page::Pack) {
            o.push_back({"New map", [this] { return handle_pack_page(LauncherInput{LauncherInput::Kind::NewMap}); }});
            o.push_back({"Copy maps in...",
                         [this] { return handle_pack_page(LauncherInput{LauncherInput::Kind::CopyIn}); }});
        }
        o.push_back({"Name...", text_field("Pack name", c->title, PackAction::SetName)});
        o.push_back({"Author...", text_field("Author", c->author, PackAction::SetAuthor)});
        o.push_back({"Description...", text_field("Description", c->description, PackAction::SetDescription)});
        o.push_back({"Title picture...", [action] { return action(PackAction::ChooseTitleImage); }});
        o.push_back({"Remove title picture", [action] { return action(PackAction::ClearTitleImage); }});
        o.push_back({"Export as ZIP...", [action] { return action(PackAction::ExportZip); }});
        o.push_back({"Export for the original game...", [action] { return action(PackAction::ExportDos); }});
    } else {
        o.push_back({"Edit a copy", [action] { return action(PackAction::EditCopy); }});
        o.push_back({"Export as ZIP...", [action] { return action(PackAction::ExportZip); }});
    }
    if (c->deletable) {
        // Yours or added to the library: its folder or ZIP goes (records and
        // replays stay, should it come back).
#if defined(_WIN32)
        const char* where = "It goes to the Recycle Bin";
#else
        const char* where = "This can't be undone";
#endif
        o.push_back({"Delete pack...", [this, action, name = c->title, where] {
                         open_menu("Delete " + name + "?",
                                   {{"Delete", [action] { return action(PackAction::DeletePack); }},
                                    {"Cancel", [] { return LauncherCommand{}; }}},
                                   where);
                         modal_.cursor = 1;
                         return LauncherCommand{};
                     }});
    }
    open_menu(c->title, std::move(o));
}

void LibraryView::open_background_chooser() {
    const LauncherCard* c = selected();
    if (c == nullptr || road_cursor_ < 1 || std::size_t(road_cursor_) > c->maps.size()) return;
    const LauncherMap& map = c->maps[std::size_t(road_cursor_ - 1)];
    std::vector<BackgroundGame> others;
    std::set<std::string> seen{c->edition};
    for (const auto& g : cards_) {
        if (g.pack || !g.playable || g.edition.empty() || !seen.insert(g.edition).second) continue;
        others.push_back({g.edition, g.subtitle});
    }
    chooser_pack_ = c->id;
    chooser_map_ = std::size_t(road_cursor_);
    chooser_.open(map.name, c->edition, std::move(others), map.world, map.game, map.own_picture,
                  "own:" + c->id + ":" + map.id);
}

void LibraryView::open_road_menu() {
    const LauncherCard* c = selected();
    if (c == nullptr || road_cursor_ < 1 || std::size_t(road_cursor_) > c->road_list.size()) return;
    const LauncherRoad& r = c->road_list[std::size_t(road_cursor_ - 1)];
    if (!r.present) return;
    const std::string id = c->id;
    const std::size_t road = std::size_t(road_cursor_);
    std::vector<Modal::Option> o;
    o.push_back({"Play", [id, road] { return LauncherCommand(LauncherCommand::Kind::Launch, id, {}, road); }});
    if (r.ghost) {
        o.push_back({"Watch best replay", [id, road] { return LauncherCommand(LauncherCommand::Kind::Watch, id, {}, road); }});
    }
    o.push_back({"Replays...", [id, road] { return LauncherCommand(LauncherCommand::Kind::Runs, id, {}, road); }});
    o.push_back({"Copy to a pack...", [this, road] {
                     if (const LauncherCard* s = selected()) {
                         auto list = marked_or_cursor();
                         if (std::find(list.begin(), list.end(), road) == list.end()) list = {road};
                         open_copy_menu(*s, list);
                     }
                     return LauncherCommand{};
                 }});
    o.push_back({marks_.count(road) ? "Unmark" : "Mark", [this, road] {
                     if (!marks_.erase(road)) marks_.insert(road);
                     return LauncherCommand{};
                 }});
    open_menu("Road " + std::to_string(road), std::move(o));
}

void LibraryView::open_card_menu() {
    const LauncherCard* c = selected();
    if (c == nullptr) return;
    if (c->pack) {
        open_pack_menu();
        // Opening it comes first.
        const std::string title = c->title;
        if (c->playable || c->own_pack) {
            modal_.options.insert(modal_.options.begin(), {"Open", [this] {
                                                               open_page(1);
                                                               return LauncherCommand{};
                                                           }});
        }
        if (c->playable && !c->maps.empty()) {
            modal_.options.insert(modal_.options.begin() + 1,
                                  {"Play", [id = c->id] { return LauncherCommand(LauncherCommand::Kind::Launch, id, {}, 1); }});
        }
        return;
    }
    if (!c->playable) return;
    open_menu(c->title, {{"Open", [this] {
                              open_page(0);
                              return LauncherCommand{};
                          }},
                         {"Play the original game", [id = c->id] {
                              return LauncherCommand(LauncherCommand::Kind::Launch, id, {}, 0);
                          }}},
              c->subtitle);
}

// Footer hints are buttons too: a click acts like the key.
void LibraryView::draw_footer(UiCanvas& cv, int x, int bottom, int width, std::vector<FooterButton> buttons,
                              Rgba colour) {
    const int s = scale_;
    const int h = footer_row();
    // The key in front of the action means nothing to a finger. In a row
    // too narrow for every button, the shorter names.
    bool brief = false;
    const auto text = [&](const FooterButton& b) {
        const std::string& label = brief && !b.brief.empty() ? b.brief : b.label;
        return touch_ || b.key.empty() ? label : b.key + " " + label;
    };
    const auto row_width = [&]() {
        int w = 0;
        for (const auto& b : buttons) w += UiCanvas::text_width(text(b), s) + 8 * s + 4 * s;
        return w;
    };
    brief = row_width() - 4 * s > width;
    const int natural = row_width();
    // With touch, the buttons share the row (wider targets).
    const int spare = touch_ && !buttons.empty() ? std::max(0, (width - natural) / int(buttons.size())) : 0;
    int bx = x;
    for (auto& b : buttons) {
        const std::string shown = text(b);
        const int w = UiCanvas::text_width(shown, s) + 8 * s + spare;
        if (bx + w > x + width) {
            cv.note_text_problem("left out: " + shown);
            break;
        }
        b.rect = {bx, bottom - h, w, h};
        cv.fill(b.rect, rgb(0x1d2050, 200));
        cv.text(bx + (w - UiCanvas::text_width(shown, s)) / 2 * (touch_ ? 1 : 0) + (touch_ ? 0 : 4 * s),
                bottom - h + (h - 7 * s) / 2, shown, colour, s);
        bx += w + 4 * s;
    }
    footer_ = std::move(buttons);
}

// ------------------------------------------------------------------ input

LauncherCommand LibraryView::handle(const LauncherInput& in) {
    using K = LauncherInput::Kind;
    if (chooser_.active()) {
        GridInput g{GridInput::Kind::Motion, in.x, in.y};
        switch (in.kind) {
        case K::Up: g.kind = GridInput::Kind::Up; break;
        case K::Down: g.kind = GridInput::Kind::Down; break;
        case K::Left: g.kind = GridInput::Kind::Left; break;
        case K::Right: g.kind = GridInput::Kind::Right; break;
        case K::Confirm:
        case K::Mark: g.kind = GridInput::Kind::Confirm; break;
        case K::Back:
        case K::Context: g.kind = GridInput::Kind::Back; break;
        case K::Click:
        case K::DoubleClick: g.kind = GridInput::Kind::Click; break;
        case K::Wheel: g.kind = GridInput::Kind::Wheel; break;
        case K::Scroll: g.kind = GridInput::Kind::Scroll; break;  // y: how far, canvas pixels
        case K::Motion: break;
        default: return {};
        }
        const BackgroundChoice choice = chooser_.handle(g);
        LauncherCommand cmd;
        if (choice.kind == BackgroundChoice::Kind::World || choice.kind == BackgroundChoice::Kind::OwnPicture) {
            cmd = {LauncherCommand::Kind::Pack, chooser_pack_, {}, chooser_map_};
            cmd.action = choice.kind == BackgroundChoice::Kind::World ? PackAction::SetWorld : PackAction::ChoosePicture;
            cmd.value = choice.world;
            cmd.text = choice.edition;
        }
        return cmd;
    }
    if (modal_.kind != Modal::Kind::None) return handle_modal(in);
    // A click on a footer (or the grid's header) button acts like its key.
    if (in.kind == K::Click) {
        for (const auto& b : footer_) {
            if (b.rect.w > 0 && b.rect.contains(int(in.x), int(in.y))) {
                return handle(LauncherInput{b.kind, -1, -1});
            }
        }
        for (const auto& b : header_buttons_) {
            if (page_ == Page::Grid && b.rect.w > 0 && b.rect.contains(int(in.x), int(in.y))) {
                return handle(LauncherInput{b.kind, -1, -1});
            }
        }
    }
    switch (page_) {
    case Page::Game: return handle_game_page(in);
    case Page::Pack: return handle_pack_page(in);
    case Page::Grid: break;
    }
    return handle_grid(in);
}

LauncherCommand LibraryView::handle_grid(const LauncherInput& in) {
    using K = LauncherInput::Kind;
    LauncherCommand cmd;
    const std::size_t n = grid_items();
    auto move = [&](int delta) {
        if (n == 0) return;
        const int next = std::clamp(int(selection_) + delta, 0, int(n) - 1);
        selection_ = std::size_t(next);
        ensure_visible();
    };
    auto open = [&]() {
        if (const auto* c = selected()) {
            if (c->playable || (c->pack && c->own_pack)) open_page(1);
        } else if (new_pack_tile() && selection_ == visible_.size()) {
            open_prompt("Pack name", "", [](const std::string& name) {
                LauncherCommand c(LauncherCommand::Kind::NewPack);
                c.text = name;
                return c;
            });
        }
    };
    if (filter_editing_) {
        if (in.kind == K::Text) {
            filter_ += UiCanvas::typed(in.text);
            rebuild_visible();
            return cmd;
        }
        if (in.kind == K::Backspace) {
            UiCanvas::erase_last(filter_);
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
    case K::Confirm: open(); break;
    case K::Settings: cmd.kind = LauncherCommand::Kind::Settings; break;
    case K::Back:
        if (!copy_target_.empty()) {
            // Cancel copying: back to the pack it was for.
            const std::string target = copy_target_;
            copy_target_.clear();
            rebuild_visible();
            select_id(target);
            open_page(1);
        } else if (!filter_.empty()) {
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
            if (in.kind == K::DoubleClick || again) open();
        }
        break;
    }
    case K::Context: {
        if (in.x >= 0) {
            const int hit = hit_test(in.x, in.y);
            if (hit < 0) break;
            selection_ = std::size_t(hit);
        }
        if (copy_target_.empty()) open_card_menu();
        break;
    }
    case K::MapMenu:
    case K::PackMenu: if (copy_target_.empty()) open_card_menu(); break;
    case K::Delete: {
        // Del on a pack's card: its menu, at Delete pack.
        const LauncherCard* c = selected();
        if (c == nullptr || !c->pack || !c->deletable || !copy_target_.empty()) break;
        open_card_menu();
        modal_.cursor = modal_.options.size() - 1;
        break;
    }
    case K::Wheel:
        scroll_grid_by(-int(std::round(in.y)) * row_pitch());
        break;
    case K::Scroll:
        scroll_grid_by(-int(std::round(in.y)));
        break;
    case K::Drop: cmd = {LauncherCommand::Kind::Import, {}, in.text}; break;
    default: break;
    }
    return cmd;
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
    auto copying = [&]() { return !copy_target_.empty(); };
    auto copy_now = [&]() {
        auto list = marked_or_cursor();
        list.erase(std::remove_if(list.begin(), list.end(), [&](std::size_t r) { return !road_ok(int(r)) || r == 0; }),
                   list.end());
        if (list.empty()) return;
        cmd = {LauncherCommand::Kind::CopyMaps, c->id, copy_target_};
        cmd.roads = list;
        copy_target_.clear();
        marks_.clear();
    };
    auto launch = [&](int r) {
        if (copying()) {
            copy_now();
        } else if (road_ok(r)) {
            cmd = {LauncherCommand::Kind::Launch, c->id, {}, std::size_t(r)};
        }
    };
    // Item 0 is "play from the intro"; roads form 10 rows (worlds) x 3.
    switch (in.kind) {
    case K::Back:
        if (!marks_.empty()) marks_.clear();
        else page_ = Page::Grid;
        break;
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
    case K::Mark:
        if (road_cursor_ > 0 && road_ok(road_cursor_)) {
            const std::size_t r = std::size_t(road_cursor_);
            if (!marks_.erase(r)) marks_.insert(r);
        }
        break;
    case K::Editor:
    case K::CopyIn:
        if (copying()) {
            copy_now();
        } else {
            auto list = marked_or_cursor();
            list.erase(std::remove_if(list.begin(), list.end(),
                                      [&](std::size_t r) { return r == 0 || !road_ok(int(r)); }),
                       list.end());
            open_copy_menu(*c, std::move(list));
        }
        break;
    case K::Settings: cmd.kind = LauncherCommand::Kind::Settings; break;
    case K::Watch:
        if (road_cursor_ > 0 && road_ok(road_cursor_) && c->road_list[std::size_t(road_cursor_ - 1)].ghost) {
            cmd = {LauncherCommand::Kind::Watch, c->id, {}, std::size_t(road_cursor_)};
        }
        break;
    case K::Motion: hover_road_ = road_hit(in.x, in.y); break;
    case K::Click: {
        // A click or tap selects (and previews); a double click/tap or Enter
        // plays, a long press opens the road's menu. While roads are being
        // marked for copying, a tap marks or unmarks one.
        const int hit = road_hit(in.x, in.y);
        if (hit >= 0) road_cursor_ = hit;
        if (hit > 0 && in.touch && (copying() || !marks_.empty()) && road_ok(hit)) {
            if (!marks_.erase(std::size_t(hit))) marks_.insert(std::size_t(hit));
        }
        break;
    }
    case K::Runs:
        if (road_cursor_ > 0 && road_ok(road_cursor_)) {
            cmd = {LauncherCommand::Kind::Runs, c->id, {}, std::size_t(road_cursor_)};
        }
        break;
    case K::Context:
    case K::MapMenu: {
        if (copying()) break;
        if (in.kind == K::Context && in.x >= 0) {
            const int hit = road_hit(in.x, in.y);
            if (hit <= 0 || !road_ok(hit)) break;
            road_cursor_ = hit;
        }
        open_road_menu();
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

LauncherCommand LibraryView::handle_pack_page(const LauncherInput& in) {
    using K = LauncherInput::Kind;
    LauncherCommand cmd;
    const LauncherCard* c = selected();
    if (c == nullptr) {
        page_ = Page::Grid;
        return cmd;
    }
    const int n = int(c->maps.size());
    const bool copying = !copy_target_.empty();
    auto valid = [&](int r) { return r >= 1 && r <= n; };
    auto action = [&](PackAction a) {
        cmd = {LauncherCommand::Kind::Pack, c->id, {}, std::size_t(std::max(0, road_cursor_))};
        cmd.action = a;
    };
    auto copy_now = [&]() {
        auto list = marked_or_cursor();
        if (list.empty()) return;
        cmd = {LauncherCommand::Kind::CopyMaps, c->id, copy_target_};
        cmd.roads = list;
        copy_target_.clear();
        marks_.clear();
    };
    switch (in.kind) {
    case K::Back:
        if (!marks_.empty()) marks_.clear();
        else page_ = Page::Grid;
        break;
    case K::Up:
    case K::Left:
        if (road_cursor_ > 1) --road_cursor_;
        break;
    case K::Down:
    case K::Right:
        if (road_cursor_ < n) ++road_cursor_;
        break;
    case K::PageUp: road_cursor_ = std::max(n ? 1 : 0, road_cursor_ - 10); break;
    case K::PageDown: road_cursor_ = std::min(n, road_cursor_ + 10); break;
    case K::Home: road_cursor_ = n ? 1 : 0; break;
    case K::End: road_cursor_ = n; break;
    case K::Confirm:
        if (copying) copy_now();
        else if (valid(road_cursor_)) cmd = {LauncherCommand::Kind::Launch, c->id, {}, std::size_t(road_cursor_)};
        break;
    case K::Mark:
        if (valid(road_cursor_)) {
            const std::size_t r = std::size_t(road_cursor_);
            if (!marks_.erase(r)) marks_.insert(r);
        }
        break;
    case K::Editor:
        if (copying) {
            copy_now();
        } else if (valid(road_cursor_)) {
            if (c->own_pack) {
                cmd = {LauncherCommand::Kind::Edit, c->id, {}, std::size_t(road_cursor_)};
            } else {
                open_menu("Not your pack",
                          {{"Edit a copy", [id = c->id] {
                                LauncherCommand k(LauncherCommand::Kind::Pack, id);
                                k.action = PackAction::EditCopy;
                                return k;
                            }},
                           {"Copy to a pack...", [this, r = std::size_t(road_cursor_)] {
                                if (const LauncherCard* s = selected()) open_copy_menu(*s, {r});
                                return LauncherCommand{};
                            }}});
            }
        }
        break;
    case K::NewMap:
        if (c->own_pack && !copying) action(PackAction::NewMap);
        break;
    case K::CopyIn:
        if (copying) {
            copy_now();
        } else if (c->own_pack) {
            copy_target_ = c->id;
            copy_target_name_ = c->title;
            page_ = Page::Grid;
            marks_.clear();
            rebuild_visible();
        } else if (valid(road_cursor_)) {
            open_copy_menu(*c, marked_or_cursor());
        }
        break;
    case K::MapMenu: if (!copying) open_map_menu(); break;
    case K::PackMenu: if (!copying) open_pack_menu(); break;
    case K::Delete:
        if (c->own_pack && valid(road_cursor_) && !copying) {
            road_cursor_ = std::clamp(road_cursor_, 1, n);
            open_map_menu();
            modal_.cursor = modal_.options.size() - 1;  // Delete map...
        }
        break;
    case K::Settings: cmd.kind = LauncherCommand::Kind::Settings; break;
    case K::Watch:
        if (valid(road_cursor_) && !copying && c->maps[std::size_t(road_cursor_ - 1)].stats.ghost) {
            cmd = {LauncherCommand::Kind::Watch, c->id, {}, std::size_t(road_cursor_)};
        }
        break;
    case K::Runs:
        if (valid(road_cursor_) && !copying) {
            cmd = {LauncherCommand::Kind::Runs, c->id, {}, std::size_t(road_cursor_)};
        }
        break;
    case K::Scroll: {
        // A finger drags the list a line at a time.
        map_scroll_rest_ -= in.y;
        const int lines = int(map_scroll_rest_ / float(std::max(1, map_line_h_)));
        map_scroll_rest_ -= float(lines * map_line_h_);
        map_scroll_ = std::max(0, map_scroll_ + lines);
        break;
    }
    case K::Wheel:
        map_scroll_ = std::max(0, map_scroll_ - int(std::round(in.y)) * 3);
        break;
    case K::Motion: hover_road_ = road_hit(in.x, in.y); break;
    case K::Click:
    case K::DoubleClick:
    case K::Context: {
        if (in.kind == K::Context && in.x < 0) {
            if (!copying && valid(road_cursor_)) open_map_menu();
            break;
        }
        const int hit = road_hit(in.x, in.y);
        if (hit < 1) break;
        road_cursor_ = hit;
        if (in.kind == K::Context && !copying) open_map_menu();
        else if (in.kind == K::DoubleClick) {
            if (copying) copy_now();
            else cmd = {LauncherCommand::Kind::Launch, c->id, {}, std::size_t(hit)};
        }
        break;
    }
    default: break;
    }
    return cmd;
}

bool LibraryView::road_preview(std::size_t& road, UiRect& rect) const {
    const LauncherCard* c = selected();
    if (c == nullptr || road_cursor_ <= 0) return false;
    if (page_ == Page::Game) {
        const auto& list = c->road_list;
        if (std::size_t(road_cursor_) > list.size() || !list[std::size_t(road_cursor_ - 1)].present) return false;
    } else if (page_ == Page::Pack) {
        if (std::size_t(road_cursor_) > c->maps.size() || !c->playable) return false;
    } else {
        return false;
    }
    road = std::size_t(road_cursor_);
    rect = preview_rect_;
    return rect.w > 0 && rect.h > 0;
}

// ------------------------------------------------------------------ drawing

void LibraryView::draw(UiCanvas& cv, double t) {
    layout(cv.width(), cv.height());
    text_field_ = {};  // set again by whichever text field is drawn
    if (page_ == Page::Game && selected()) draw_game_page(cv, t);
    else if (page_ == Page::Pack && selected()) draw_pack_page(cv, t);
    else draw_grid(cv, t);
    if (modal_.kind != Modal::Kind::None) draw_modal(cv, t);
    if (chooser_.active()) chooser_.draw(cv, {0, 0, cv.width(), cv.height()}, t, pictures_);
}

void LibraryView::draw_grid(UiCanvas& cv, double t) {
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
    std::size_t games = 0, packs = 0;
    for (const auto& c : cards_) (c.pack ? packs : games)++;
    std::string info = plural(games, "game", "games");
    if (packs) info += ", " + plural(packs, "pack", "packs");
    if (visible_.size() != cards_.size()) info = std::to_string(visible_.size()) + " shown of " + info;
    // The sort order, a rescan and the search are buttons in the header (with
    // a finger they look like buttons; their tap area is the header's lower
    // half).
    header_buttons_.clear();
    using HK = LauncherInput::Kind;
    auto header_button = [&](int x, const std::string& label, HK kind, Rgba colour) {
        const int w = UiCanvas::text_width(label, s) + (touch_ ? 12 * s : 0);
        if (touch_) cv.fill({x, 23 * s, w, 14 * s}, rgb(0x1d2050, 200));
        cv.text(x + (touch_ ? 6 * s : 0), 27 * s, label, colour, s);
        header_buttons_.push_back({{}, label, kind, {x, 18 * s, w, 22 * s}});
        return w;
    };
    if (!copy_target_.empty()) {
        cv.text_clipped(gap_ * 2, 27 * s, "Copying into " + copy_target_name_ + " - pick a game or pack", kWarn, s,
                        cv.width() * 3 / 4 - gap_ * 2);
    } else {
        int x = gap_ * 2;
        cv.text(x, 27 * s, info, kDim, s);
        x += UiCanvas::text_width(info + "   ", s);
        x += header_button(x, "Sorted by " + std::string(sort_name(sort_)), HK::CycleSort, kDim) + 6 * s;
        if (touch_) header_button(x, "Refresh", HK::Refresh, kDim);
    }
    const std::string filter_line =
        filter_editing_ ? "Search: " + filter_ + ((int(t * 2) % 2) ? "_" : " ")
                        : (filter_.empty() ? std::string(touch_ ? "Search" : "/ Search") : "Search: " + filter_);
    const int filter_w = UiCanvas::text_width(filter_line, s) + (touch_ ? 12 * s : 0);
    header_button(cv.width() - gap_ * 2 - filter_w, filter_line, HK::ToggleFilterEditing,
                  filter_editing_ ? kText : kDim);
    text_field_ = filter_editing_ ? header_buttons_.back().rect : UiRect{};

    if (visible_.empty()) {
        if (cards_.empty()) {
            // Nothing can be dropped onto a touch screen.
            cv.text(grid_.x, grid_.y + 20 * s, "Add your SkyRoads games", kText, 2 * s);
            const int how = cv.text_wrapped(grid_.x, grid_.y + 44 * s,
                                            touch_ ? "Copy a game folder or ZIP into:"
                                                   : "Drop a game folder or ZIP here, or copy it into:",
                                            kDim, s, grid_.w, 2, 11 * s);
            const std::string folder = games_folder();
            const int lines = std::clamp(int(UiCanvas::wrap(folder, s, grid_.w - 16 * s).size()), 1, 3);
            cv.text_wrapped(grid_.x + 16 * s, grid_.y + (44 + 11 * how + 5) * s, folder, kAccent, s, grid_.w - 16 * s,
                            lines, 11 * s);
        } else if (!filter_.empty()) {
            cv.text(grid_.x, grid_.y + 20 * s, "Nothing matches your search", kText, s);
        }
    }

    // Cards scroll by pixels; those partly under the header or footer are
    // cut at the grid's edge.
    scroll_grid_by(0);
    cv.set_clip(grid_);
    for (std::size_t i = 0; i < grid_items(); ++i) {
        const int row = int(i) / columns_;
        const int col = int(i) % columns_;
        const UiRect r{grid_.x + col * (card_w_ + gap_), grid_.y + row * row_pitch() - scroll_y_, card_w_,
                       card_h_};
        if (r.y + r.h <= grid_.y || r.y >= grid_.y + grid_.h) continue;
        const bool sel = i == selection_;
        if (i == visible_.size()) {
            // The New pack tile.
            cv.fill(r, int(i) == hover_ || sel ? rgb(0x1d2050, 200) : rgb(0x14163a, 160));
            const UiRect thumb{r.x + 2 * s, r.y + 2 * s, r.w - 4 * s, thumb_h_ - 4 * s};
            const int plus = std::max(8 * s, thumb.h / 3);
            const int cx = thumb.x + thumb.w / 2, cy = thumb.y + thumb.h / 2;
            cv.fill({cx - plus / 2, cy - s, plus, 2 * s}, kAccent);
            cv.fill({cx - s, cy - plus / 2, 2 * s, plus}, kAccent);
            cv.text_clipped(r.x + 6 * s, r.y + thumb_h_ + 2 * s, "New pack", kText, s, r.w - 12 * s);
            cv.text_clipped(r.x + 6 * s, r.y + thumb_h_ + 13 * s, "Your own maps", kDim, std::max(1, s - 1),
                            r.w - 12 * s);
            if (sel) pulse_frame(cv, r, t, 2 * s);
            continue;
        }
        const auto& c = cards_[visible_[i]];
        cv.fill(r, int(i) == hover_ || sel ? kCardHover : kCard);
        const UiRect thumb{r.x + 2 * s, r.y + 2 * s, r.w - 4 * s, thumb_h_ - 4 * s};
        if (!c.thumbnail.empty()) {
            cv.blit_rgba(thumb, c.thumbnail, 320, 200);
            if (!c.playable) cv.fill(thumb, rgb(0x000000, 150));
        } else {
            cv.vertical_gradient(thumb, rgb(0x20245a), rgb(0x0a0c22));
            cv.text(thumb.x + 8 * s, thumb.y + thumb.h / 2 - 4 * s, c.pack ? "Pack" : "No preview", kDim, s);
        }
        if (c.pack) {
            const char* tag = c.own_pack ? "YOURS" : "PACK";
            const int tw = UiCanvas::text_width(tag, std::max(1, s - 1)) + 6 * s;
            cv.fill({thumb.x + 4 * s, thumb.y + 4 * s, tw, 10 * s}, rgb(0x000000, 160));
            cv.text(thumb.x + 7 * s, thumb.y + 6 * s, tag, c.own_pack ? kAccent2 : kAccent, std::max(1, s - 1));
        }
        cv.text_wrapped(r.x + 6 * s, r.y + thumb_h_ + 2 * s, c.title, kText, s, r.w - 12 * s, title_lines_,
                        11 * s);
        // Details in a smaller face so they fit narrow cards.
        const int ds = std::max(1, s - 1);
        const int details_y = r.y + thumb_h_ + 13 * s + (title_lines_ - 1) * 11 * s;
        // Detail lines are spaced for their own (smaller) face.
        cv.text_wrapped(r.x + 6 * s, details_y, c.subtitle, kDim, ds, r.w - 12 * s, detail_lines_, 10 * ds);
        const int stats_y = details_y + 10 * s + 10 * ds * (detail_lines_ - 1);
        // A version or file warning sits on the picture, like a pack's tag.
        const std::string badge = c.pack ? std::string() : compat_badge(c.compatibility);
        if (!badge.empty()) {
            const int bw = std::min(UiCanvas::text_width(badge, ds) + 6 * s, thumb.w - 8 * s);
            cv.fill({thumb.x + 4 * s, thumb.y + 4 * s, bw, 10 * s}, rgb(0x000000, 160));
            cv.text_clipped(thumb.x + 7 * s, thumb.y + 6 * s, badge, compat_color(c.compatibility), ds,
                            bw - 6 * s);
        }
        const bool narrow = UiCanvas::text_width(card_stats(c), ds) > r.w - 12 * s;
        cv.text_clipped(r.x + 6 * s, stats_y, card_stats(c, narrow), c.playable ? kDim : kWarn, ds, r.w - 12 * s);
        if (sel) pulse_frame(cv, r, t, 2 * s);
    }
    cv.clear_clip();

    // Detail panel
    const int extra = footer_row() - 11 * s;  // a touch-sized footer row
    const UiRect panel{gap_ * 2, cv.height() - 76 * s - extra + gap_ / 2, cv.width() - gap_ * 4, 66 * s + extra};
    cv.fill(panel, kPanel);
    const int detail_w = status_.empty() ? panel.w - 16 * s : panel.w / 2 - 16 * s;
    if (const auto* c = selected()) {
        cv.text_clipped(panel.x + 8 * s, panel.y + 6 * s, c->title, kText, s, panel.w / 2 - 16 * s);
        cv.text_clipped(panel.x + 8 * s, panel.y + 17 * s, c->subtitle, kDim, s, detail_w);
        std::string line;
        Rgba colour = kDim;
        if (c->pack) {
            line = !c->playable            ? kNeedsGame
                   : !c->description.empty() ? c->description
                   : c->own_pack           ? "Your pack"
                                           : "Shared pack - edit a copy to change it";
            if (!c->playable) colour = kWarn;
        } else if (c->compatibility == Compatibility::Incomplete) {
            line = "Files are missing - can't be played";
            colour = kBad;
        } else if (c->compatibility == Compatibility::Compatible) {
            line = "Unknown version - plays with the standard rules";
            colour = kWarn;
        }
        cv.text_wrapped(panel.x + 8 * s, panel.y + 30 * s, line, colour, s, detail_w, 1, 11 * s);
    } else if (new_pack_tile() && selection_ == visible_.size()) {
        cv.text(panel.x + 8 * s, panel.y + 6 * s, "New pack", kText, s);
        cv.text_wrapped(panel.x + 8 * s, panel.y + 17 * s,
                        "Your own maps: new ones, or roads copied from a game", kDim, s, detail_w, 2, 13 * s);
    }
    using K = LauncherInput::Kind;
    if (copy_target_.empty()) {
        // A game's menu is its Options, a pack's the Pack menu of its page.
        std::vector<FooterButton> buttons;
        if (grid_items() > 0) buttons.push_back({"Enter", "Open", K::Confirm});
        if (const auto* c = selected()) {
            if (c->pack) buttons.push_back({"P", "Pack", K::PackMenu});
            else if (c->playable) buttons.push_back({"M", "Options", K::PackMenu});
        }
        buttons.push_back({"S", "Settings", K::Settings});
        buttons.push_back({"/", "Search", K::ToggleFilterEditing});
        buttons.push_back({"Esc", "Quit", K::Back});
        draw_footer(cv, panel.x + 8 * s, panel.y + panel.h - 2 * s, panel.w - 16 * s, std::move(buttons), kAccent);
    } else {
        draw_footer(cv, panel.x + 8 * s, panel.y + panel.h - 2 * s, panel.w - 16 * s,
                    {{"Enter", "Open", K::Confirm}, {"Esc", "Cancel copying", K::Back}}, kWarn);
    }
    if (!status_.empty()) {
        cv.text_wrapped(panel.x + panel.w / 2, panel.y + 6 * s, status_, kGood, s, panel.w / 2 - 8 * s, 2,
                        11 * s);
    }
}

void LibraryView::draw_preview_box(UiCanvas& cv, const LauncherCard& c, bool show_thumbnail) {
    const int s = scale_;
    const int top = 40 * s + gap_;
    const int left_w = std::max(200 * s, cv.width() * 42 / 100);
    // The shell draws a live 3D view of the selected road here.
    preview_rect_ = {gap_ * 2, top, left_w - gap_ * 2, (left_w - gap_ * 2) * 9 / 16};
    cv.fill(preview_rect_, rgb(0x000000));
    if (show_thumbnail && !c.thumbnail.empty()) {
        const int tw = preview_rect_.h * 4 / 3;
        const UiRect thumb{preview_rect_.x + (preview_rect_.w - tw) / 2, preview_rect_.y, tw, preview_rect_.h};
        cv.blit_rgba(thumb, c.thumbnail, 320, 200);
    }
    cv.frame(preview_rect_, rgb(0x3fd0ff, 140), std::max(1, s / 2));
}

void LibraryView::draw_game_page(UiCanvas& cv, double t) {
    const LauncherCard& c = *selected();
    const int s = scale_;
    cv.vertical_gradient({0, 0, cv.width(), cv.height()}, kBgTop, kBgBottom);
    cv.fill({0, 0, cv.width(), 40 * s}, rgb(0x000000, 120));
    cv.text_clipped(gap_ * 2, 8 * s, c.title, kAccent, 2 * s, cv.width() - gap_ * 4);
    cv.text_clipped(gap_ * 2, 27 * s, c.subtitle, kDim, s, cv.width() - gap_ * 4);

    const int top = 40 * s + gap_;
    const int left_w = std::max(200 * s, cv.width() * 42 / 100);
    draw_preview_box(cv, c, road_cursor_ == 0 || c.road_list.empty());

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
        cv.text(preview_rect_.x, y, "Road " + std::to_string(road_cursor_), kText, 2 * s);
        y += 20 * s;
        cv.text(preview_rect_.x, y,
                r.best_ticks ? "Best time  " + RoadStats::format_ticks(r.best_ticks) : std::string("No best time yet"),
                r.best_ticks ? kGood : kDim, s);
        y += 11 * s;
        if (r.finished) {
            cv.text(preview_rect_.x, y,
                    "Finished " + std::to_string(r.finished) + (r.finished == 1 ? " time" : " times"), kDim, s);
            y += 11 * s;
        }
    } else {
        std::uint32_t finished = 0, present = 0;
        for (const auto& r : c.road_list) {
            present += r.present ? 1u : 0u;
            finished += r.finished > 0 ? 1u : 0u;
        }
        y += 20 * s * cv.text_wrapped(preview_rect_.x, y, "The original game", kText, 2 * s, preview_rect_.w, 2,
                                      20 * s);
        y += 11 * s * cv.text_wrapped(preview_rect_.x, y, "With its intro and menus", kDim, s, preview_rect_.w, 2,
                                      11 * s);
        cv.text_clipped(preview_rect_.x, y,
                        std::to_string(finished) + " of " + std::to_string(present) + " roads finished", kDim, s,
                        preview_rect_.w);
    }

    // Road grid grouped by world, labelled with the original road-select
    // art (world thumbnail and name) of this edition.
    road_rects_.assign(c.road_list.size() + 1, UiRect{});
    const int gx = left_w + gap_;
    const int gw = cv.width() - gx - gap_ * 2;
    const int foot = 3 * s + footer_row();  // the footer row and its margin
    const UiRect intro{gx, top, gw, 16 * s};
    road_rects_[0] = intro;
    cv.fill(intro, road_cursor_ == 0 ? kRowSel : hover_road_ == 0 ? rgb(0x24286a) : kCard);
    cv.text_clipped(intro.x + 8 * s, intro.y + 4 * s,
                    copy_target_.empty() ? "Play the original game" : "Copy roads into " + copy_target_name_,
                    copy_target_.empty() ? kText : kWarn, s, intro.w - 16 * s);
    const int worlds = int((c.road_list.size() + 2) / 3);
    const int grid_top = intro.y + intro.h + 4 * s;
    const int row_h = std::max(18 * s, (cv.height() - grid_top - foot - gap_ - 4 * s) / std::max(1, worlds));
    const int thumb_h = row_h - 3 * s;
    const int thumb_w = c.road_select_art.empty() ? 0 : thumb_h * 52 * 6 / (28 * 5);
    // By touch the world's name stands beside its picture, so the road cells
    // take the row's whole height (above them they would be half of it).
    const bool name_beside = touch_ && thumb_w > 0;
    const int name_beside_w = name_beside ? std::min(gw / 5, thumb_h * 160 / 11) : 0;
    const int name_h = name_beside ? std::min(thumb_h, name_beside_w * 11 / 160)
                                   : std::min(11 * s, std::max(0, row_h / 2 - 2 * s));
    for (int w = 0; w < worlds; ++w) {
        const int ry = grid_top + w * row_h;
        const int art_x = (w / 5) * 160, art_y = (w % 5) * 39;
        if (thumb_w > 0) {
            const UiRect thumb{gx, ry, thumb_w, thumb_h};
            if (std::size_t(w) < c.world_art.size() && !c.world_art[std::size_t(w)].empty()) {
                // The real background, its full width shown at VGA's 1.2
                // pixel aspect: the box's shape decides how many rows fit.
                const int rows = std::min(138, int(320 * thumb_h * 5 / (thumb_w * 6)));
                cv.blit_rgba_region(thumb, c.world_art[std::size_t(w)], 320, 138, 0, (138 - rows) / 2, 320,
                                    rows);
            } else {
                cv.blit_rgba_region(thumb, c.road_select_art, 320, 200, art_x + 8, art_y + 11, 52, 28);
            }
            const int name_w = name_beside ? name_beside_w : std::min(gw - thumb_w - 6 * s, name_h * 160 / 11);
            const int name_y = name_beside ? ry + (thumb_h - name_h) / 2 : ry;
            cv.blit_rgba_region({gx + thumb_w + 4 * s, name_y, name_w, name_h}, c.road_select_art, 320, 200,
                                art_x, art_y, 160, 11);
        } else {
            cv.text(gx, ry + 2 * s, "World " + std::to_string(w + 1), kAccent, s);
        }
        const int cells_x = gx + thumb_w + 4 * s + (name_beside ? name_beside_w + 4 * s : 0);
        const int cell_y = name_beside ? ry : ry + (thumb_w > 0 ? name_h + s : 11 * s);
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
            const bool marked = marks_.count(i + 1) > 0;
            cv.fill(cell, !r.present ? rgb(0x0c0d22) : marked ? rgb(0x4a2a74) : sel ? kRowSel
                          : hov ? rgb(0x24286a) : kCard);
            const Rgba status = !r.present ? kDim : r.finished ? kGood : r.attempts ? kWarn : kDim;
            cv.fill({cell.x, cell.y, 3 * s, cell.h}, status);
            // Its number, then its best time or how often it was finished
            // (a road the game lacks: the number alone, dimmed).
            std::string label = (marked ? "+" : "") + std::to_string(i + 1);
            if (r.present && r.best_ticks) {
                label += (name_beside ? " " : "  ") + RoadStats::format_ticks(r.best_ticks);
            } else if (r.present && r.finished) {
                label += "  " + std::to_string(r.finished) + "x";
            }
            cv.text_clipped(cell.x + 6 * s, cell.y + (cell.h - 8 * s) / 2, label,
                            !r.present ? kDim : r.best_ticks ? kGood : kText, s, cell.w - 8 * s);
            if (sel) pulse_frame(cv, cell, t, std::max(1, s));
        }
    }
    if (road_cursor_ == 0) pulse_frame(cv, intro, t, std::max(1, s));
    using K = LauncherInput::Kind;
    const bool road_selected = road_cursor_ > 0 && std::size_t(road_cursor_) <= c.road_list.size();
    const bool can_watch = road_selected && c.road_list[std::size_t(road_cursor_ - 1)].ghost;
    std::vector<FooterButton> buttons;
    if (!copy_target_.empty()) {
        buttons.push_back({"Enter", marks_.empty() ? "Copy this road" : "Copy " + plural(marks_.size(), "road", "roads"),
                           K::Confirm});
        buttons.push_back({"Space", "Mark", K::Mark});
        buttons.push_back({"Esc", "Back", K::Back});
    } else if (!marks_.empty()) {
        buttons.push_back({"E", "Copy " + plural(marks_.size(), "road", "roads") + " to a pack", K::Editor});
        buttons.push_back({"Space", "Mark", K::Mark});
        buttons.push_back({"Esc", "Clear", K::Back});
    } else {
        // A finger gets the selected road's common actions (copying and
        // marking are under Options); keys get those two as well.
        buttons.push_back({"Enter", "Play", K::Confirm});
        if (can_watch) buttons.push_back({"R", "Watch best", K::Watch, {}, "Watch"});
        if (road_selected && touch_) buttons.push_back({{}, "Replays", K::Runs});
        if (road_selected && !touch_) {
            buttons.push_back({"E", "Copy to a pack", K::Editor});
            buttons.push_back({"Space", "Mark", K::Mark});
        }
        if (road_selected) buttons.push_back({"M", "Options", K::MapMenu});
        buttons.push_back({"Esc", "Back", K::Back});
    }
    draw_footer(cv, gap_ * 2, cv.height() - 5 * s, cv.width() - gap_ * 4, std::move(buttons),
                copy_target_.empty() ? kAccent : kWarn);
    if (!status_.empty()) {
        cv.text_clipped(preview_rect_.x, cv.height() - foot - 13 * s, status_, kGood, s, left_w - gap_ * 3);
    }
}

void LibraryView::draw_pack_page(UiCanvas& cv, double t) {
    const LauncherCard& c = *selected();
    const int s = scale_;
    cv.vertical_gradient({0, 0, cv.width(), cv.height()}, kBgTop, kBgBottom);
    cv.fill({0, 0, cv.width(), 40 * s}, rgb(0x000000, 120));
    cv.text_clipped(gap_ * 2, 8 * s, c.title, kAccent, 2 * s, cv.width() - gap_ * 4);
    std::string sub = c.subtitle;
    if (!c.own_pack) sub += "   (shared)";
    cv.text_clipped(gap_ * 2, 27 * s, sub, kDim, s, cv.width() - gap_ * 4);

    const int top = 40 * s + gap_;
    const int left_w = std::max(200 * s, cv.width() * 42 / 100);
    const bool has_map = road_cursor_ >= 1 && std::size_t(road_cursor_) <= c.maps.size();
    draw_preview_box(cv, c, !has_map || !c.playable);

    int y = preview_rect_.y + preview_rect_.h + 8 * s;
    const int text_w = preview_rect_.w;
    if (has_map) {
        const LauncherMap& m = c.maps[std::size_t(road_cursor_ - 1)];
        if (UiCanvas::wrap(m.name, 2 * s, text_w).size() <= 2) {
            y += 20 * s * cv.text_wrapped(preview_rect_.x, y, m.name, kText, 2 * s, text_w, 2, 20 * s);
        } else {
            y += 11 * s * cv.text_wrapped(preview_rect_.x, y, m.name, kText, s, text_w, 3, 11 * s) + 4 * s;
        }
        y += 11 * s * cv.text_wrapped(preview_rect_.x, y,
                                      "Map " + std::to_string(road_cursor_) + " of " +
                                          std::to_string(c.maps.size()) + "   " + m.look_label,
                                      kDim, s, text_w, 2, 11 * s);
        if (!m.look_note.empty()) {
            y += 11 * s * cv.text_wrapped(preview_rect_.x, y, m.look_note, kWarn, s, text_w, 3, 11 * s);
        }
        cv.text(preview_rect_.x, y,
                m.stats.best_ticks ? "Best time  " + RoadStats::format_ticks(m.stats.best_ticks)
                                   : std::string("No best time yet"),
                m.stats.best_ticks ? kGood : kDim, s);
        y += 11 * s;
    }
    if (!c.description.empty()) {
        y += 4 * s;
        y += 11 * s * cv.text_wrapped(preview_rect_.x, y, c.description, kDim, s, text_w, 4, 11 * s);
    }
    if (!c.base_note.empty()) {
        y += 4 * s;
        y += 11 * s * cv.text_wrapped(preview_rect_.x, y, c.base_note, kDim, s, text_w, 3, 11 * s);
    }
    if (!c.playable) cv.text_wrapped(preview_rect_.x, y + 4 * s, kNeedsGame, kWarn, s, text_w, 2, 11 * s);

    // Map list with section headings.
    const int gx = left_w + gap_;
    const int gw = cv.width() - gx - gap_ * 2;
    const int foot = 3 * s + footer_row();  // the footer row and its margin
    // Finger-height rows by touch (a finger scrolls the list).
    const int line_h = touch_ ? std::max(14 * s, touch_target_ * 3 / 4) : 14 * s;
    const int text_dy = touch_ ? (line_h - 2 * s - 7 * s) / 2 : 3 * s;  // text in the middle of a row
    const UiRect list{gx, top, gw, cv.height() - top - foot - gap_};
    cv.fill(list, rgb(0x0c0d22, 160));
    struct Line {
        int map;  // 1-based, 0 = heading
        std::string heading;
    };
    std::vector<Line> lines;
    for (std::size_t i = 0; i < c.maps.size(); ++i) {
        if (!c.maps[i].section.empty()) lines.push_back({0, c.maps[i].section});
        lines.push_back({int(i) + 1, {}});
    }
    const int rows = std::max(1, list.h / line_h);
    map_line_h_ = line_h;
    // Bring the cursor's line into view when the cursor has moved (scrolling
    // by wheel or finger leaves it be).
    const bool cursor_moved = road_cursor_ != map_cursor_shown_;
    map_cursor_shown_ = road_cursor_;
    for (std::size_t k = 0; cursor_moved && k < lines.size(); ++k) {
        if (lines[k].map == road_cursor_) {
            if (int(k) < map_scroll_) map_scroll_ = std::max(0, int(k) - 1);
            if (int(k) >= map_scroll_ + rows) map_scroll_ = int(k) - rows + 1;
        }
    }
    map_scroll_ = std::clamp(map_scroll_, 0, std::max(0, int(lines.size()) - rows));
    road_rects_.assign(c.maps.size() + 1, UiRect{});
    for (int k = 0; k < rows && map_scroll_ + k < int(lines.size()); ++k) {
        const Line& line = lines[std::size_t(map_scroll_ + k)];
        const UiRect r{list.x + 2 * s, list.y + 2 * s + k * line_h, list.w - 4 * s, line_h - 2 * s};
        if (line.map == 0) {
            cv.text_clipped(r.x + 4 * s, r.y + text_dy, line.heading, kAccent2, s, r.w - 8 * s);
            continue;
        }
        const LauncherMap& m = c.maps[std::size_t(line.map - 1)];
        road_rects_[std::size_t(line.map)] = r;
        const bool sel = line.map == road_cursor_;
        const bool marked = marks_.count(std::size_t(line.map)) > 0;
        cv.fill(r, marked ? rgb(0x4a2a74) : sel ? kRowSel : line.map == hover_road_ ? rgb(0x24286a) : kCard);
        const Rgba status = m.stats.completions ? kGood : m.stats.attempts ? kWarn : kDim;
        cv.fill({r.x, r.y, 3 * s, r.h}, status);
        const std::string number = (marked ? "+" : "") + std::to_string(line.map);
        cv.text(r.x + 6 * s, r.y + text_dy, number, kDim, s);
        const std::string best = m.stats.best_ticks ? RoadStats::format_ticks(m.stats.best_ticks) : std::string();
        const int best_w = UiCanvas::text_width(best, s);
        // The number column is as wide as the longest number ("+12").
        const int number_w = UiCanvas::text_width("+" + std::to_string(c.maps.size()) + " ", s);
        cv.text_list_item(r.x + 6 * s + number_w, r.y + text_dy, m.name, kText, s,
                          r.w - number_w - best_w - 20 * s);
        if (!best.empty()) cv.text(r.x + r.w - best_w - 6 * s, r.y + text_dy, best, kGood, s);
        if (sel) pulse_frame(cv, r, t, std::max(1, s));
    }
    if (c.maps.empty()) {
        // What to do first: the two footer buttons, by name (and key).
        const char* const empty = !c.own_pack ? "No maps"
                                  : touch_    ? "No maps yet - New map, Copy maps in"
                                              : "No maps yet - N New map, C Copy maps in";
        cv.text_clipped(list.x + 8 * s, list.y + 8 * s, empty, kDim, s, list.w - 16 * s);
    }

    using K = LauncherInput::Kind;
    const bool can_watch = has_map && c.maps[std::size_t(road_cursor_ - 1)].stats.ghost;
    std::vector<FooterButton> buttons;
    if (!copy_target_.empty()) {
        buttons.push_back({"Enter", marks_.empty() ? "Copy this map" : "Copy " + plural(marks_.size(), "map", "maps"),
                           K::Confirm});
        buttons.push_back({"Space", "Mark", K::Mark});
        buttons.push_back({"Esc", "Back", K::Back});
    } else {
        // A finger gets the selected map's common actions (editing, renaming
        // and the rest are under Map; a new map and copying in under Pack,
        // or here while the pack is empty). Keys get those three as well.
        if (has_map && c.playable) buttons.push_back({"Enter", "Play", K::Confirm});
        if (can_watch) buttons.push_back({"R", "Watch best", K::Watch, {}, "Watch"});
        if (has_map && touch_) buttons.push_back({{}, "Replays", K::Runs});
        if (has_map && c.own_pack && !touch_) buttons.push_back({"E", "Edit", K::Editor});
        if (c.own_pack && (!touch_ || c.maps.empty())) {
            buttons.push_back({"N", "New map", K::NewMap, {}, "New"});
            buttons.push_back({"C", "Copy maps in", K::CopyIn, {}, "Copy in"});
        }
        if (has_map) buttons.push_back({"M", "Map", K::MapMenu});
        buttons.push_back({"P", "Pack", K::PackMenu});
        buttons.push_back({"Esc", "Back", K::Back});
    }
    draw_footer(cv, gap_ * 2, cv.height() - 5 * s, cv.width() - gap_ * 4, std::move(buttons),
                copy_target_.empty() ? kAccent : kWarn);
    if (!status_.empty()) {
        cv.text_clipped(preview_rect_.x, cv.height() - foot - 13 * s, status_, kGood, s, left_w - gap_ * 3);
    }
}

void LibraryView::draw_modal(UiCanvas& cv, double t) {
    const int s = scale_;
    Modal& m = modal_;
    cv.fill({0, 0, cv.width(), cv.height()}, rgb(0x000000, 140));
    // Lists with a right-hand column (replay times) get more room.
    bool details = false;
    for (const auto& o : m.options) details = details || !o.detail.empty();
    const int w = std::min(cv.width() - 4 * gap_, (details ? 380 : 300) * s);
    const int row_h = std::max(14 * s, touch_ ? touch_target_ : 0);
    modal_row_h_ = row_h + 2 * s;
    // A long title or message wraps (two and three lines).
    const int text_w = w - 16 * s;
    const int title_lines = std::clamp(int(UiCanvas::wrap(m.title, s, text_w).size()), 1, 2);
    const int message_lines =
        m.message.empty() ? 0 : std::clamp(int(UiCanvas::wrap(m.message, s, text_w).size()), 1, 3);
    int h = 12 * s + 11 * s * title_lines + 3 * s;
    if (message_lines > 0) h += 11 * s * message_lines + s;
    // A long list shows the rows that fit and scrolls with the cursor.
    const int room = std::max(row_h + 2 * s, cv.height() - 2 * gap_ - h - 6 * s);
    const std::size_t fit = std::size_t(std::max(1, room / (row_h + 2 * s)));
    m.page = std::min(fit, std::max<std::size_t>(1, m.options.size()));
    if (m.cursor < m.first) m.first = m.cursor;
    if (m.cursor >= m.first + m.page) m.first = m.cursor + 1 - m.page;
    if (m.first + m.page > m.options.size()) m.first = m.options.size() > m.page ? m.options.size() - m.page : 0;
    h += m.kind == Modal::Kind::Text ? 22 * s + 2 * row_h : int(std::min(m.options.size(), m.page)) * (row_h + 2 * s);
    h += 6 * s;
    // A text prompt by touch sits at the top: the on-screen keyboard covers
    // the lower part of the screen (most of it in landscape).
    const bool keyboard = touch_ && m.kind == Modal::Kind::Text;
    const UiRect f{(cv.width() - w) / 2, keyboard ? gap_ : std::max(gap_, (cv.height() - h) / 2), w, h};
    m.frame = f;
    cv.fill(f, rgb(0x10122e));
    cv.frame(f, rgb(0x3fd0ff, 160), std::max(1, s));
    int y = f.y + 8 * s;
    cv.text_wrapped(f.x + 8 * s, y, m.title, kAccent, s, text_w, title_lines, 11 * s);
    y += 11 * s * title_lines + 3 * s;
    if (message_lines > 0) {
        cv.text_wrapped(f.x + 8 * s, y, m.message, kDim, s, text_w, message_lines, 11 * s);
        y += 11 * s * message_lines + s;
    }
    if (m.kind == Modal::Kind::Text) {
        const UiRect field{f.x + 8 * s, y, f.w - 16 * s, row_h};
        cv.fill(field, rgb(0x05061a));
        cv.frame(field, kAccent, std::max(1, s));
        const std::string shown = m.text + ((int(t * 2) % 2) ? "_" : " ");
        // The end of a long text: where it is being typed.
        const std::size_t max_chars = std::size_t(std::max(1, (field.w - 8 * s) / (8 * s)));
        const std::size_t chars = UiCanvas::length(shown);
        const std::string tail = chars > max_chars ? shown.substr(UiCanvas::offset(shown, chars - max_chars)) : shown;
        cv.text(field.x + 4 * s, field.y + (field.h - 8 * s) / 2, tail, kText, s);
        text_field_ = field;
        const int bw = std::max(50 * s, touch_ ? 2 * row_h : 0);
        const int bh = std::max(12 * s, row_h);
        m.ok = {f.x + f.w - 8 * s - bw, field.y + field.h + 4 * s, bw, bh};
        m.cancel = {m.ok.x - bw - 4 * s, m.ok.y, bw, bh};
        cv.fill(m.ok, kRowSel);
        cv.frame(m.ok, kAccent, std::max(1, s));
        cv.text(m.ok.x + (bw - UiCanvas::text_width("OK", s)) / 2, m.ok.y + (bh - 8 * s) / 2, "OK", kText, s);
        cv.fill(m.cancel, kCard);
        cv.text(m.cancel.x + (bw - UiCanvas::text_width("Cancel", s)) / 2, m.cancel.y + (bh - 8 * s) / 2, "Cancel",
                kDim, s);
        return;
    }
    m.rects.assign(m.options.size(), UiRect{});
    const bool scrolls = m.options.size() > m.page;
    const int bar = scrolls ? 4 * s : 0;
    const int list_y = y;
    for (std::size_t i = m.first; i < m.options.size() && i < m.first + m.page; ++i) {
        const UiRect r{f.x + 8 * s, y, f.w - 16 * s - bar, row_h};
        m.rects[i] = r;
        const bool sel = i == m.cursor;
        cv.fill(r, sel ? kRowSel : kCard);
        const std::string& detail = m.options[i].detail;
        const int dw = detail.empty() ? 0 : UiCanvas::text_width(detail, s) + 8 * s;
        const int ty = r.y + (r.h - 8 * s) / 2;
        cv.text_clipped(r.x + 6 * s, ty, m.options[i].label, sel ? kText : kDim, s, r.w - 12 * s - dw);
        if (!detail.empty()) {
            cv.text(r.x + r.w - 6 * s - UiCanvas::text_width(detail, s), ty, detail, sel ? kAccent : kDim, s);
        }
        if (sel) pulse_frame(cv, r, t, std::max(1, s));
        y += row_h + 2 * s;
    }
    if (scrolls) {
        // Scroll bar: where the visible rows sit in the whole list.
        const int track_h = y - list_y - 2 * s;
        const UiRect track{f.x + f.w - 8 * s - bar + s, list_y, bar - s, track_h};
        cv.fill(track, kCard);
        const int n = int(m.options.size());
        const int th = std::max(4 * s, track_h * int(m.page) / n);
        const int ty = list_y + (track_h - th) * int(m.first) / std::max(1, n - int(m.page));
        cv.fill({track.x, ty, track.w, th}, kAccent);
    }
}

} // namespace skyroads
