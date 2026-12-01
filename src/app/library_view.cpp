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
    for (std::size_t i = 0; i < grid_items(); ++i) {
        const int row = int(i) / columns_ - scroll_rows_;
        const int col = int(i) % columns_;
        if (row < 0 || row >= visible_rows_) continue;
        const UiRect r{grid_.x + col * (card_w_ + gap_), grid_.y + row * (card_h_ + gap_), card_w_, card_h_};
        if (r.contains(int(x), int(y))) return int(i);
    }
    return -1;
}

void LibraryView::open_game_page() { open_page(0); }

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
        case K::Text: m.text += in.text; break;
        case K::Backspace:
            // Remove one UTF-8 character.
            while (!m.text.empty() && (static_cast<unsigned char>(m.text.back()) & 0xC0) == 0x80) m.text.pop_back();
            if (!m.text.empty()) m.text.pop_back();
            break;
        case K::Confirm: {
            auto done = std::move(m.done);
            const std::string text = m.text;
            modal_ = {};
            if (done) cmd = done(text);
            break;
        }
        case K::Back: modal_ = {}; break;
        case K::Click:
            if (!m.frame.contains(int(in.x), int(in.y))) modal_ = {};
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
    switch (in.kind) {
    case K::Up: if (n) m.cursor = (m.cursor + n - 1) % n; break;
    case K::Down: if (n) m.cursor = (m.cursor + 1) % n; break;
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
    const std::string what = roads.size() == 1 ? (source.pack ? "this map" : "this road")
                                               : plural(roads.size(), "map", "maps");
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
                           open_prompt("Name the new pack", "", [id, roads](const std::string& name) {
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
    o.push_back({"Play from here", [id, road] { return LauncherCommand(LauncherCommand::Kind::Launch, id, {}, road); }});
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
                     open_prompt("Rename the map", name, [action](const std::string& t) {
                         return action(PackAction::RenameMap, t);
                     });
                     return LauncherCommand{};
                 }});
    o.push_back({"Background...", [this, action, map, base = c->edition] {
                     // The base game's worlds, another game's, or a picture.
                     auto worlds_of = [this, action, map](std::string edition, std::string title) {
                         std::vector<Modal::Option> worlds;
                         const bool current = !map.own_picture && map.game == edition;
                         for (int w = 0; w < 10; ++w) {
                             const bool here = current && w == map.world;
                             worlds.push_back({std::string(here ? "> " : "  ") + "World " + std::to_string(w + 1),
                                               [action, w, edition] { return action(PackAction::SetWorld, edition, w); }});
                         }
                         open_menu(title, std::move(worlds));
                         if (current) modal_.cursor = std::size_t(std::clamp(map.world, 0, 9));
                     };
                     std::vector<Modal::Option> o2;
                     o2.push_back({"Worlds of the base game...", [worlds_of] {
                                       worlds_of({}, "Background");
                                       return LauncherCommand{};
                                   }});
                     std::set<std::string> seen{base};
                     for (const auto& g : cards_) {
                         if (g.pack || !g.playable || g.edition.empty() || !seen.insert(g.edition).second) continue;
                         o2.push_back({"Worlds of " + g.title + " (" + g.subtitle + ")...",
                                       [worlds_of, edition = g.edition, title = g.title] {
                                           worlds_of(edition, "Worlds of " + title);
                                           return LauncherCommand{};
                                       }});
                     }
                     o2.push_back({"Own picture...", [action] { return action(PackAction::ChoosePicture); }});
                     open_menu("Background of " + map.name, std::move(o2), "Now: " + map.look_label);
                     return LauncherCommand{};
                 }});
    o.push_back({"Section heading...", [this, action, section = map.section] {
                     open_prompt("Heading before this map (empty for none)", section,
                                 [action](const std::string& t) { return action(PackAction::SetSection, t); });
                     return LauncherCommand{};
                 }});
    o.push_back({"Duplicate", [action] { return action(PackAction::DuplicateMap); }});
    if (road > 1) o.push_back({"Move up", [action] { return action(PackAction::MoveUp); }});
    if (road < c->maps.size()) o.push_back({"Move down", [action] { return action(PackAction::MoveDown); }});
    o.push_back({"Copy to another pack...", [this, road] {
                     if (const LauncherCard* s = selected()) open_copy_menu(*s, {road});
                     return LauncherCommand{};
                 }});
    o.push_back({"Remove...", [this, action, name = map.name] {
                     open_menu("Remove " + name + "?",
                               {{"Remove", [action] { return action(PackAction::RemoveMap); }},
                                {"Keep", [] { return LauncherCommand{}; }}},
                               "Its best runs and stats are kept.");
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
        o.push_back({"Name...", text_field("Pack name", c->title, PackAction::SetName)});
        o.push_back({"Author...", text_field("Author", c->author, PackAction::SetAuthor)});
        o.push_back({"Description...", text_field("Description", c->description, PackAction::SetDescription)});
        o.push_back({"Title image...", [action] { return action(PackAction::ChooseTitleImage); }});
        o.push_back({"Remove title image", [action] { return action(PackAction::ClearTitleImage); }});
        o.push_back({"Export as ZIP", [action] { return action(PackAction::ExportZip); }});
        o.push_back({"Export for DOS", [action] { return action(PackAction::ExportDos); }});
        o.push_back({"Delete pack...", [this, action, name = c->title] {
                         open_menu("Delete " + name + "?",
                                   {{"Delete", [action] { return action(PackAction::DeletePack); }},
                                    {"Keep", [] { return LauncherCommand{}; }}},
                                   "It goes to the recycle bin folder of your packs.");
                         modal_.cursor = 1;
                         return LauncherCommand{};
                     }});
    } else {
        o.push_back({"Edit a copy", [action] { return action(PackAction::EditCopy); }});
        o.push_back({"Export as ZIP", [action] { return action(PackAction::ExportZip); }});
    }
    open_menu(c->title, std::move(o));
}

// ------------------------------------------------------------------ input

LauncherCommand LibraryView::handle(const LauncherInput& in) {
    if (modal_.kind != Modal::Kind::None) return handle_modal(in);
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
            open_prompt("Name your pack", "", [](const std::string& name) {
                LauncherCommand c(LauncherCommand::Kind::NewPack);
                c.text = name;
                return c;
            });
        }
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
    case K::Wheel:
        scroll_rows_ = std::max(0, scroll_rows_ - int(std::round(in.y)));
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
    case K::Context: {
        const int hit = road_hit(in.x, in.y);
        if (hit > 0 && road_ok(hit)) {
            road_cursor_ = hit;
            open_copy_menu(*c, marked_or_cursor());
        }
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
                open_menu("This pack can't be changed",
                          {{"Edit a copy of the pack", [id = c->id] {
                                LauncherCommand k(LauncherCommand::Kind::Pack, id);
                                k.action = PackAction::EditCopy;
                                return k;
                            }},
                           {"Copy this map to a pack...", [this, r = std::size_t(road_cursor_)] {
                                if (const LauncherCard* s = selected()) open_copy_menu(*s, {r});
                                return LauncherCommand{};
                            }}},
                          "It isn't one of your packs.");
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
            modal_.cursor = modal_.options.size() - 1;  // Remove...
        }
        break;
    case K::Settings: cmd.kind = LauncherCommand::Kind::Settings; break;
    case K::Watch:
        if (watch_available_ && valid(road_cursor_) && !copying) {
            cmd = {LauncherCommand::Kind::Watch, c->id, {}, std::size_t(road_cursor_)};
        }
        break;
    case K::Wheel:
        map_scroll_ = std::max(0, map_scroll_ - int(std::round(in.y)) * 3);
        break;
    case K::Motion: hover_road_ = road_hit(in.x, in.y); break;
    case K::Click:
    case K::DoubleClick:
    case K::Context: {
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
    if (page_ == Page::Game && selected()) draw_game_page(cv, t);
    else if (page_ == Page::Pack && selected()) draw_pack_page(cv, t);
    else draw_grid(cv, t);
    if (modal_.kind != Modal::Kind::None) draw_modal(cv, t);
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
    info += "   Sorted by " + std::string(sort_name(sort_));
    if (!copy_target_.empty()) info = "Copy maps into " + copy_target_name_ + ": open a game or pack";
    cv.text_clipped(gap_ * 2, 27 * s, info, copy_target_.empty() ? kDim : kWarn, s, cv.width() / 2);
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
        } else if (!filter_.empty()) {
            cv.text(grid_.x, grid_.y + 20 * s, "Nothing matches your search.", kText, s);
        }
    }

    for (std::size_t i = 0; i < grid_items(); ++i) {
        const int row = int(i) / columns_ - scroll_rows_;
        const int col = int(i) % columns_;
        if (row < 0 || row >= visible_rows_) continue;
        const UiRect r{grid_.x + col * (card_w_ + gap_), grid_.y + row * (card_h_ + gap_), card_w_, card_h_};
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
        cv.text_clipped(r.x + 6 * s, r.y + thumb_h_ + 2 * s, c.title, kText, s, r.w - 12 * s);
        // Details in a smaller face so they fit narrow cards.
        const int ds = std::max(1, s - 1);
        cv.text_clipped(r.x + 6 * s, r.y + thumb_h_ + 13 * s, c.subtitle, kDim, ds, r.w - 12 * s);
        std::string stats;
        if (c.playable) {
            stats = std::to_string(c.completed) + " of " + std::to_string(c.roads) +
                    (c.pack ? " maps finished" : " roads finished");
        } else if (c.pack) {
            stats = "Its base game is missing";
        }
        const std::string badge = c.pack ? std::string() : compat_badge(c.compatibility);
        int bw = 0;
        if (!badge.empty()) {
            bw = UiCanvas::text_width(badge, ds) + 6 * s;
            cv.fill({r.x + r.w - bw - 6 * s, r.y + thumb_h_ + 21 * s, bw, 10 * s}, rgb(0x000000, 140));
            cv.text(r.x + r.w - bw - 3 * s, r.y + thumb_h_ + 23 * s, badge, compat_color(c.compatibility), ds);
        }
        cv.text_clipped(r.x + 6 * s, r.y + thumb_h_ + 23 * s, stats, c.playable ? kDim : kWarn, ds,
                        r.w - bw - 16 * s);
        if (sel) pulse_frame(cv, r, t, 2 * s);
    }

    // Detail panel
    const UiRect panel{gap_ * 2, cv.height() - 76 * s + gap_ / 2, cv.width() - gap_ * 4, 66 * s};
    cv.fill(panel, kPanel);
    if (const auto* c = selected()) {
        cv.text_clipped(panel.x + 8 * s, panel.y + 6 * s, c->title, kText, s, panel.w / 2 - 16 * s);
        cv.text_clipped(panel.x + 8 * s, panel.y + 17 * s, c->subtitle, kDim, s, panel.w - 16 * s);
        std::string line;
        Rgba colour = kDim;
        if (c->pack) {
            line = !c->description.empty() ? c->description
                 : !c->playable           ? "Its base game isn't in your library."
                                          : plural(c->maps.size(), "map", "maps");
            if (!c->playable) colour = kWarn;
        } else if (c->compatibility == "incomplete") {
            line = "Some game files are missing, so this copy can't be played.";
            colour = kBad;
        } else if (c->compatibility == "compatible") {
            line = "This version isn't in our list of known editions. It plays with the standard rules.";
            colour = kWarn;
        } else if (c->playable) {
            line = std::to_string(c->roads) + " roads, " + std::to_string(c->completed) + " finished";
        }
        cv.text_clipped(panel.x + 8 * s, panel.y + 30 * s, line, colour, s, panel.w - 16 * s);
    } else if (new_pack_tile() && selection_ == visible_.size()) {
        cv.text(panel.x + 8 * s, panel.y + 6 * s, "New pack", kText, s);
        cv.text_clipped(panel.x + 8 * s, panel.y + 17 * s,
                        "A collection of your own maps: make new ones or copy roads from your games.", kDim, s,
                        panel.w - 16 * s);
    }
    const std::string hints = copy_target_.empty() ? "Enter Open  S Settings  / Search  Esc Quit"
                                                   : "Enter Open  Esc Cancel copying";
    cv.text_clipped(panel.x + 8 * s, panel.y + panel.h - 11 * s, hints, kAccent, s, panel.w - 16 * s);
    if (!status_.empty()) {
        cv.text_clipped(panel.x + panel.w / 2, panel.y + 6 * s, status_, kGood, s, panel.w / 2 - 8 * s);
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
        cv.text(preview_rect_.x, y, "The original game", kText, 2 * s);
        y += 20 * s;
        cv.text(preview_rect_.x, y, "Intro, menus and road select as in 1993.", kDim, s);
        y += 11 * s;
        cv.text(preview_rect_.x, y,
                std::to_string(finished) + " of " + std::to_string(present) + " roads finished", kDim, s);
    }

    // Road grid grouped by world, labelled with the original road-select
    // art (world thumbnail and name) of this edition.
    road_rects_.assign(c.road_list.size() + 1, UiRect{});
    const int gx = left_w + gap_;
    const int gw = cv.width() - gx - gap_ * 2;
    const int foot = 14 * s;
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
            cv.text(gx, ry + 2 * s, "World " + std::to_string(w + 1), kAccent, s);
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
            const bool marked = marks_.count(i + 1) > 0;
            cv.fill(cell, !r.present ? rgb(0x0c0d22) : marked ? rgb(0x4a2a74) : sel ? kRowSel
                          : hov ? rgb(0x24286a) : kCard);
            const Rgba status = !r.present ? kDim : r.finished ? kGood : r.attempts ? kWarn : kDim;
            cv.fill({cell.x, cell.y, 3 * s, cell.h}, status);
            std::string label = (marked ? "+" : "") + std::to_string(i + 1);
            if (!r.present) label += "  -";
            else if (r.best_ticks) label += "  " + RoadStats::format_ticks(r.best_ticks);
            else if (r.finished) label += "  x" + std::to_string(r.finished);
            cv.text_clipped(cell.x + 6 * s, cell.y + (cell.h - 8 * s) / 2, label,
                            !r.present ? kDim : r.best_ticks ? kGood : kText, s, cell.w - 8 * s);
            if (sel) pulse_frame(cv, cell, t, std::max(1, s));
        }
    }
    if (road_cursor_ == 0) pulse_frame(cv, intro, t, std::max(1, s));
    std::string hints;
    if (!copy_target_.empty()) {
        hints = marks_.empty() ? "Enter Copy this road  Space Mark  Esc Back"
                               : "Enter Copy " + plural(marks_.size(), "road", "roads") + "  Space Mark  Esc Back";
    } else if (!marks_.empty()) {
        hints = "E Copy " + plural(marks_.size(), "road", "roads") + " to a pack  Space Mark  Esc Clear";
    } else {
        hints = "Enter Play  ";
        if (watch_available_ && road_cursor_ > 0) hints += "R Watch  ";
        hints += road_cursor_ > 0 ? "E Copy to a pack  Space Mark  Esc Back" : "Esc Back";
    }
    cv.text_clipped(gap_ * 2, cv.height() - foot, hints, copy_target_.empty() ? kAccent : kWarn, s,
                    cv.width() - gap_ * 4);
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
    if (!c.own_pack) sub += "   (read-only)";
    cv.text_clipped(gap_ * 2, 27 * s, sub, kDim, s, cv.width() - gap_ * 4);

    const int top = 40 * s + gap_;
    const int left_w = std::max(200 * s, cv.width() * 42 / 100);
    const bool has_map = road_cursor_ >= 1 && std::size_t(road_cursor_) <= c.maps.size();
    draw_preview_box(cv, c, !has_map || !c.playable);

    int y = preview_rect_.y + preview_rect_.h + 8 * s;
    const int text_w = preview_rect_.w;
    if (has_map) {
        const LauncherMap& m = c.maps[std::size_t(road_cursor_ - 1)];
        cv.text_clipped(preview_rect_.x, y, m.name, kText, 2 * s, text_w);
        y += 20 * s;
        cv.text_clipped(preview_rect_.x, y,
                        "Map " + std::to_string(road_cursor_) + " of " + std::to_string(c.maps.size()) + "   " +
                            m.look_label,
                        kDim, s, text_w);
        y += 11 * s;
        cv.text(preview_rect_.x, y,
                m.stats.best_ticks ? "Best time  " + RoadStats::format_ticks(m.stats.best_ticks)
                                   : std::string("No best time yet"),
                m.stats.best_ticks ? kGood : kDim, s);
        y += 11 * s;
    } else {
        cv.text_clipped(preview_rect_.x, y, c.maps.empty() ? "No maps yet" : c.title, kText, 2 * s, text_w);
        y += 20 * s;
    }
    if (!c.description.empty()) {
        y += 4 * s;
        cv.text_clipped(preview_rect_.x, y, c.description, kDim, s, text_w);
        y += 11 * s;
    }
    if (!c.playable) {
        cv.text_clipped(preview_rect_.x, y + 4 * s, "Its base game isn't in your library, so it can't be played.",
                        kWarn, s, text_w);
    }

    // Map list with section headings.
    const int gx = left_w + gap_;
    const int gw = cv.width() - gx - gap_ * 2;
    const int foot = 14 * s;
    const int line_h = 14 * s;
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
    // Keep the cursor's line in view.
    for (std::size_t k = 0; k < lines.size(); ++k) {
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
            cv.text_clipped(r.x + 4 * s, r.y + 3 * s, line.heading, kAccent2, s, r.w - 8 * s);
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
        cv.text(r.x + 6 * s, r.y + 3 * s, number, kDim, s);
        const std::string best = m.stats.best_ticks ? RoadStats::format_ticks(m.stats.best_ticks) : std::string();
        const int best_w = UiCanvas::text_width(best, s);
        cv.text_clipped(r.x + 6 * s + 5 * 8 * s, r.y + 3 * s, m.name, kText, s, r.w - 5 * 8 * s - best_w - 20 * s);
        if (!best.empty()) cv.text(r.x + r.w - best_w - 6 * s, r.y + 3 * s, best, kGood, s);
        if (sel) pulse_frame(cv, r, t, std::max(1, s));
    }
    if (c.maps.empty()) {
        cv.text_clipped(list.x + 8 * s, list.y + 8 * s,
                        c.own_pack ? "N  New map        C  Copy maps in from a game or pack" : "This pack has no maps.",
                        kDim, s, list.w - 16 * s);
    }

    std::string hints;
    if (!copy_target_.empty()) {
        hints = marks_.empty() ? "Enter Copy this map  Space Mark  Esc Back"
                               : "Enter Copy " + plural(marks_.size(), "map", "maps") + "  Space Mark  Esc Back";
    } else if (c.own_pack) {
        hints = "Enter Play  E Edit  N New  C Copy in  M Map  P Pack";
        if (watch_available_ && has_map) hints += "  R Watch";
        hints += "  Esc Back";
    } else {
        hints = "Enter Play  ";
        if (watch_available_ && has_map) hints += "R Watch  ";
        hints += "M Map  P Pack  Esc Back";
    }
    cv.text_clipped(gap_ * 2, cv.height() - foot, hints, copy_target_.empty() ? kAccent : kWarn, s,
                    cv.width() - gap_ * 4);
    if (!status_.empty()) {
        cv.text_clipped(preview_rect_.x, cv.height() - foot - 13 * s, status_, kGood, s, left_w - gap_ * 3);
    }
}

void LibraryView::draw_modal(UiCanvas& cv, double t) {
    const int s = scale_;
    Modal& m = modal_;
    cv.fill({0, 0, cv.width(), cv.height()}, rgb(0x000000, 140));
    const int w = std::min(cv.width() - 4 * gap_, 300 * s);
    const int row_h = 14 * s;
    int h = 26 * s;
    if (!m.message.empty()) h += 12 * s;
    h += m.kind == Modal::Kind::Text ? 20 * s : int(m.options.size()) * (row_h + 2 * s);
    h += 6 * s;
    const UiRect f{(cv.width() - w) / 2, std::max(gap_, (cv.height() - h) / 2), w, h};
    m.frame = f;
    cv.fill(f, rgb(0x10122e));
    cv.frame(f, rgb(0x3fd0ff, 160), std::max(1, s));
    int y = f.y + 8 * s;
    cv.text_clipped(f.x + 8 * s, y, m.title, kAccent, s, f.w - 16 * s);
    y += 14 * s;
    if (!m.message.empty()) {
        cv.text_clipped(f.x + 8 * s, y, m.message, kDim, s, f.w - 16 * s);
        y += 12 * s;
    }
    if (m.kind == Modal::Kind::Text) {
        const UiRect field{f.x + 8 * s, y, f.w - 16 * s, 14 * s};
        cv.fill(field, rgb(0x05061a));
        cv.frame(field, kAccent, std::max(1, s));
        const std::string shown = m.text + ((int(t * 2) % 2) ? "_" : " ");
        const int max_chars = std::max(1, (field.w - 8 * s) / (8 * s));
        const std::string tail = int(shown.size()) > max_chars ? shown.substr(shown.size() - std::size_t(max_chars)) : shown;
        cv.text(field.x + 4 * s, field.y + 3 * s, tail, kText, s);
        return;
    }
    m.rects.assign(m.options.size(), UiRect{});
    for (std::size_t i = 0; i < m.options.size(); ++i) {
        const UiRect r{f.x + 8 * s, y, f.w - 16 * s, row_h};
        m.rects[i] = r;
        const bool sel = i == m.cursor;
        cv.fill(r, sel ? kRowSel : kCard);
        cv.text_clipped(r.x + 6 * s, r.y + 3 * s, m.options[i].label, sel ? kText : kDim, s, r.w - 12 * s);
        if (sel) pulse_frame(cv, r, t, std::max(1, s));
        y += row_h + 2 * s;
    }
}

} // namespace skyroads
