#include "editor_session.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

#include "app_product.hpp"
#include "editor_view.hpp"
#include "file_io.hpp"
#include "game_session.hpp"
#include "library.hpp"
#include "menu_view.hpp"
#include "overlay_menus.hpp"
#include "picture_archive.hpp"
#include "picture_grid.hpp"
#include "product_input.hpp"
#include "product_presentation.hpp"
#include "roads_archive.hpp"
#include "settings.hpp"
#include "window_ui.hpp"

namespace shell {

namespace {

skyroads::EditorInput::Key map_key(int scancode, char& ch) {
    using K = skyroads::EditorInput::Key;
    ch = 0;
    switch (scancode) {
    case SDL_SCANCODE_UP: return K::Up;
    case SDL_SCANCODE_DOWN: return K::Down;
    case SDL_SCANCODE_LEFT: return K::Left;
    case SDL_SCANCODE_RIGHT: return K::Right;
    case SDL_SCANCODE_PAGEUP: return K::PageUp;
    case SDL_SCANCODE_PAGEDOWN: return K::PageDown;
    case SDL_SCANCODE_HOME: return K::Home;
    case SDL_SCANCODE_END: return K::End;
    case SDL_SCANCODE_INSERT: return K::Insert;
    case SDL_SCANCODE_DELETE: return K::Delete;
    case SDL_SCANCODE_BACKSPACE: return K::Backspace;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER: return K::Enter;
    case SDL_SCANCODE_ESCAPE:
    case SDL_SCANCODE_AC_BACK: return K::Escape;  // Android's back
    case SDL_SCANCODE_TAB: return K::Tab;
    default: break;
    }
    if (scancode >= SDL_SCANCODE_F1 && scancode <= SDL_SCANCODE_F12) {
        return static_cast<K>(static_cast<int>(K::F1) + (scancode - SDL_SCANCODE_F1));
    }
    const SDL_Keycode key = SDL_GetKeyFromScancode(
        static_cast<SDL_Scancode>(scancode), SDL_KMOD_NONE, false);
    if (key >= 32 && key < 127) {
        ch = static_cast<char>(key);
        return K::Char;
    }
    return K::None;
}

} // namespace

EditorSession::EditorSession(ProductPlatform& platform,
                             skyroads::Settings& settings,
                             skyroads::UserDataStore& store,
                             skyroads::GameLibrary& library,
                             const skyroads::LibraryEntry& entry,
                             std::size_t map_index)
    : platform_(platform), settings_(settings),
      store_(store), library_(library) {
    if (!entry.own_pack()) throw std::runtime_error("only your own packs can be edited");
    if (!entry.provider) throw std::runtime_error("the pack's base game is missing");
    folder_ = entry.pack_folder;
    pack_ = skyroads::Pack::load(folder_);
    if (pack_.maps.empty()) throw std::runtime_error("the pack has no maps");
    base_provider_ = entry.provider;
    resources_ = std::make_unique<skyroads::ProductResources>(
        skyroads::ProductResources::load(*base_provider_));
    open_map(std::min(map_index, pack_.maps.size() - 1));
}

EditorSession::~EditorSession() = default;

bool EditorSession::run() {
    platform_.set_ui_capture(true);
    // One finger draws; two fingers scroll and zoom (until the editor closes).
    // The editor is a keyboard's and a pointer's; a gamepad can still move
    // the cursor, try the map and leave.
    struct PointerMode {
        ProductPlatform& p;
        explicit PointerMode(ProductPlatform& platform) : p(platform) {
            p.set_touch_pointer_mode(true);
            p.set_gamepad_keys(true);
        }
        ~PointerMode() {
            p.set_touch_pointer_mode(false);
            p.set_gamepad_keys(false);
        }
    } pointer_mode(platform_);
    const std::uint64_t start = SDL_GetTicksNS();
    std::uint64_t last_input = start;
    std::uint64_t next_draw = start;
    while (true) {
        // The picture chooser is a list: a finger taps and scrolls it.
        platform_.set_touch_pointer_mode(!chooser_.active());
        platform_.pump_events();
        if (platform_.quitting()) return false;
        bool input = false;
        for (const auto& event : platform_.take_ui_events()) {
            input = true;
            if (!dispatch(event)) {
                platform_.set_text_input(false);
                return !platform_.quitting();
            }
        }
        for (std::size_t a = 0;
             a < static_cast<std::size_t>(skyroads::ProductAction::Count); ++a) {
            if (platform_.input().consume_pressed(static_cast<skyroads::ProductAction>(a))) input = true;
        }
        while (auto choice = platform_.take_file_choice()) {
            input = true;
            picture_chosen(*choice);
        }
        // The page is drawn in software: about 60 times a second just
        // after input (the pointer moving the 3D preview counts), otherwise
        // 30 (the cursor's pulse), 10 after half a minute.
        const std::uint64_t now = SDL_GetTicksNS();
        if (input) last_input = now;
        const std::uint64_t idle = now - last_input;
        const std::uint64_t interval =
            idle < UINT64_C(500000000)    ? UINT64_C(16000000)
            : idle < UINT64_C(30000000000) ? UINT64_C(1000000000) / 30
                                           : UINT64_C(1000000000) / 10;
        if (now >= next_draw) {
            next_draw = now + interval;
            draw((now - start) / 1e9);
        }
        SDL_Delay(4);
    }
}

void EditorSession::open_map(std::size_t index) {
    if (view_) stash_current();
    index_ = std::min(index, pack_.maps.size() - 1);
    const auto it = edited_.find(index_);
    skyroads::EditorDocument document(it != edited_.end() ? it->second.road : pack_.maps[index_].road);
    if (it != edited_.end()) document = std::move(it->second.document);
    edited_.erase(index_);
    if (!view_) {
        view_ = std::make_unique<skyroads::EditorView>(std::move(document));
        view_->set_preview_active(true);
        // Editing through the game's own view first (F7: top-down).
        view_->set_view3d(true);
    } else {
        view_->set_document(std::move(document));
    }
    show_title();
    view_->set_map_neighbours(index_ > 0, index_ + 1 < pack_.maps.size());
    view_->set_background_label(looks_.label(pack_, pack_.maps[index_]));
    mesh_revision_ = ~std::uint64_t(0);
}

void EditorSession::show_title() {
    platform_.set_window_title(pack_.details.name + " - " + pack_.maps[index_].name + " - SkyRoads Definitive");
}

void EditorSession::stash_current() {
    if (view_ && view_->document().dirty()) {
        edited_[index_] = {view_->document().road(), view_->document()};
    }
}

bool EditorSession::dirty() const {
    return view_->document().dirty() || !edited_.empty();
}

void EditorSession::open_background_chooser() {
    std::vector<skyroads::BackgroundGame> others;
    std::set<std::string> seen{pack_.details.base_edition};
    for (const auto& e : library_.entries()) {
        if (e.pack || !e.report.playable() || !e.report.profile) continue;
        if (!seen.insert(e.report.profile->id).second) continue;
        others.push_back({e.report.profile->id, e.subtitle});
    }
    const skyroads::PackMap& map = pack_.maps[index_];
    pictures_.set_pack(&pack_);
    chooser_.open(map.name, pack_.details.base_edition, std::move(others), map.look.world, map.look.game,
                  !map.look.image.empty(), skyroads::PictureKey::of_map(pack_.details.id, map.id));
}

void EditorSession::background_chosen(const skyroads::BackgroundChoice& choice) {
    using K = skyroads::BackgroundChoice::Kind;
    if (choice.kind == K::OwnPicture) {
        picture_requests_[platform_.ask_open_file("PNG picture", "png")] = pack_.maps[index_].id;
        return;
    }
    if (choice.kind != K::World) return;
    pack_.clear_map_picture(index_);
    pictures_.forget(skyroads::PictureKey::of_map(pack_.details.id, pack_.maps[index_].id));
    skyroads::PackLook& look = pack_.maps[index_].look;
    look.world = std::clamp(choice.world, 0, skyroads::kPackWorlds - 1);
    look.game = choice.edition == pack_.details.base_edition ? std::string() : choice.edition;
    store_background();
}

void EditorSession::picture_chosen(const ProductPlatform::FileChoice& choice) {
    const auto asked = picture_requests_.find(choice.request);
    if (asked == picture_requests_.end()) return;  // not asked for here
    const std::string map_id = std::move(asked->second);
    picture_requests_.erase(asked);
    if (choice.path.empty()) return;  // cancelled
    try {
        if (import_map_picture(pack_, map_id, skyroads::path_from_utf8(choice.path))) {
            pictures_.forget(skyroads::PictureKey::of_map(pack_.details.id, map_id));
        }
        store_background();
    } catch (const std::exception& error) {
        SDL_Log("background picture: %s", error.what());
        view_->set_status("That picture couldn't be used", true);
    }
}

void EditorSession::store_background() {
    // Only the manifest and pictures change; the map files on disk keep
    // their saved roads (edits in the editor stay unsaved).
    try {
        pack_.save(folder_);
    } catch (const std::exception& error) {
        // (Nothing on disk changed: the pack is checked before writing.)
        SDL_Log("background: %s", error.what());
        view_->set_status("The background couldn't be saved", true);
        return;
    }
    view_->set_background_label(looks_.label(pack_, pack_.maps[index_]));
    mesh_revision_ = ~std::uint64_t(0);
    view_->set_status("Background set");
}

void EditorSession::save_all() {
    stash_current();
    // A name typed in the editor renames the map in its pack.
    auto take = [&](std::size_t i, const skyroads::EditorDocument& document) {
        pack_.maps[i].road = document.road();
        if (!document.road().name.empty()) pack_.maps[i].name = document.road().name;
        pack_.maps[i].road.name = pack_.maps[i].name;
        pack_.save_map(folder_, i);
    };
    for (auto& [i, e] : edited_) take(i, e.document);
    edited_.clear();
    take(index_, view_->document());
    view_->document().mark_clean();
    show_title();
    view_->set_status("Saved");
}

bool EditorSession::dispatch(const UiEvent& e) {
    if (chooser_.active()) {
        using G = skyroads::GridInput::Kind;
        skyroads::GridInput g{G::Motion, to_canvas(e.x), to_canvas(e.y)};
        switch (e.kind) {
        case UiEvent::Kind::Key:
            switch (e.code) {
            case SDL_SCANCODE_UP: g.kind = G::Up; break;
            case SDL_SCANCODE_DOWN: g.kind = G::Down; break;
            case SDL_SCANCODE_LEFT: g.kind = G::Left; break;
            case SDL_SCANCODE_RIGHT: g.kind = G::Right; break;
            case SDL_SCANCODE_RETURN:
            case SDL_SCANCODE_KP_ENTER:
            case SDL_SCANCODE_SPACE: g.kind = G::Confirm; break;
            case SDL_SCANCODE_ESCAPE:
            case SDL_SCANCODE_BACKSPACE: g.kind = G::Back; break;
            default: return true;
            }
            break;
        case UiEvent::Kind::Click:
            g.kind = e.code == SDL_BUTTON_RIGHT ? G::Back : G::Click;
            break;
        case UiEvent::Kind::Motion: break;
        case UiEvent::Kind::Wheel:
            g.kind = G::Wheel;
            g.y = e.y;
            break;
        case UiEvent::Kind::Scroll:
            g.kind = G::Scroll;  // y: how far the finger moved, canvas pixels
            break;
        default: return true;
        }
        background_chosen(chooser_.handle(g));
        return true;
    }
    skyroads::EditorInput in;
    const SDL_Keymod mods = SDL_GetModState();
    in.shift = (mods & SDL_KMOD_SHIFT) != 0;
    in.ctrl = (mods & SDL_KMOD_CTRL) != 0;
    in.alt = (mods & SDL_KMOD_ALT) != 0;
    switch (e.kind) {
    case UiEvent::Kind::Key: {
        // Previous/next map of the pack: Alt+PageUp/PageDown.
        if (in.alt && (e.code == SDL_SCANCODE_PAGEUP || e.code == SDL_SCANCODE_PAGEDOWN)) {
            if (e.code == SDL_SCANCODE_PAGEDOWN && index_ + 1 < pack_.maps.size()) open_map(index_ + 1);
            if (e.code == SDL_SCANCODE_PAGEUP && index_ > 0) open_map(index_ - 1);
            return true;
        }
        char ch = 0;
        in.kind = skyroads::EditorInput::Kind::Key;
        in.key = map_key(e.code, ch);
        in.ch = ch;
        if (in.key == skyroads::EditorInput::Key::None) return true;
        break;
    }
    case UiEvent::Kind::Text:
        in.kind = skyroads::EditorInput::Kind::Text;
        in.text = e.text;
        break;
    case UiEvent::Kind::Click:
        in = skyroads::EditorInput::pointer(skyroads::EditorInput::Kind::PointerDown,
                                            to_canvas(e.x), to_canvas(e.y), e.code);
        break;
    case UiEvent::Kind::Release:
        // Cancelled: a second finger landed, so the press began a scroll.
        in = skyroads::EditorInput::pointer(e.cancelled ? skyroads::EditorInput::Kind::PointerCancel
                                                        : skyroads::EditorInput::Kind::PointerUp,
                                            to_canvas(e.x), to_canvas(e.y), e.code);
        break;
    case UiEvent::Kind::Motion:
        in = skyroads::EditorInput::pointer(skyroads::EditorInput::Kind::PointerMotion,
                                            to_canvas(e.x), to_canvas(e.y), e.code);
        break;
    case UiEvent::Kind::Wheel:
        in.kind = skyroads::EditorInput::Kind::Wheel;
        in.wheel_x = e.x;
        in.wheel_y = e.y;
        in.x = last_pointer_x_;
        in.y = last_pointer_y_;
        break;
    case UiEvent::Kind::Scroll: {
        // Two fingers: the content moves with them, as the wheel moves it
        // a notch (a row) at a time.
        scroll_rest_y_ += to_canvas(e.y) / float(view_->row_pixels());
        scroll_rest_x_ += to_canvas(e.x) / float(view_->row_pixels());
        const int rows = int(scroll_rest_y_), cols = int(scroll_rest_x_);
        if (rows == 0 && cols == 0) return true;
        scroll_rest_y_ -= float(rows);
        scroll_rest_x_ -= float(cols);
        in.kind = skyroads::EditorInput::Kind::Wheel;
        in.wheel_x = -float(cols);
        in.wheel_y = float(rows);
        in.x = last_pointer_x_;
        in.y = last_pointer_y_;
        break;
    }
    case UiEvent::Kind::Zoom: {
        // Spreading two fingers zooms in, as Ctrl+wheel does a step at a time.
        zoom_rest_ += std::log2(e.amount) * 2.0f;
        const int steps = int(zoom_rest_);
        if (steps == 0) return true;
        zoom_rest_ -= float(steps);
        in.kind = skyroads::EditorInput::Kind::Wheel;
        in.ctrl = true;
        in.wheel_y = float(steps);
        in.x = to_canvas(e.x);
        in.y = to_canvas(e.y);
        break;
    }
    case UiEvent::Kind::DropFile:
        return true;
    }
    if (in.kind == skyroads::EditorInput::Kind::PointerMotion) {
        last_pointer_x_ = in.x;
        last_pointer_y_ = in.y;
    }
    const skyroads::EditorCommand command = view_->handle(in);
    // A name or value field takes typed text only while it is open.
    if (view_->text_editing() != text_input_) {
        text_input_ = view_->text_editing();
        platform_.set_text_input(text_input_);
    }
    return perform(command);
}

bool EditorSession::perform(const skyroads::EditorCommand& command) {
    using C = skyroads::EditorCommand::Kind;
    try {
        switch (command.kind) {
        case C::None: return true;
        case C::Quit: {
            if (!dirty()) return false;
            skyroads::MenuView menu;
            menu.set_title("UNSAVED CHANGES");
            menu.set_subtitle(pack_.details.name);
            enum class Item { Save, Discard, Cancel };
            const std::pair<Item, const char*> rows[] = {
                {Item::Save, "Save"}, {Item::Discard, "Discard"}, {Item::Cancel, "Cancel"}};
            std::vector<std::string> labels;
            for (const auto& row : rows) labels.push_back(row.second);
            menu.set_actions(std::move(labels));
            const int choice = run_menu(platform_, settings_, menu, false);
            platform_.set_ui_capture(true);
            switch (choice < 0 ? Item::Cancel : rows[choice].first) {
            case Item::Save:
                save_all();
                return false;
            case Item::Discard: return false;
            case Item::Cancel: break;
            }
            return true;  // Cancel (or Back) stays
        }
        case C::Preview3D:
            view_->set_preview_active(!view_->preview_active());
            return true;
        case C::Save:
            save_all();
            return true;
        case C::Background:
            open_background_chooser();
            return true;
        case C::Playtest:
            playtest(command.row);
            return !platform_.quitting();
        case C::PreviousMap:
            if (index_ > 0) open_map(index_ - 1);
            return true;
        case C::NextMap:
            if (index_ + 1 < pack_.maps.size()) open_map(index_ + 1);
            return true;
        }
    } catch (const std::exception& error) {
        view_->set_status(error.what(), true);
    }
    return true;
}

void EditorSession::playtest(std::size_t from_row) {
    // The ship starts on row 3; a playtest from row R plays the road
    // from R-3 on, so the first controllable row is R.
    skyroads::RoadDocument road = view_->document().road();
    const std::size_t first = from_row > 3 ? from_row - 3 : 0;
    if (first > 0 && first < road.rows.size()) {
        road.rows.erase(road.rows.begin(), road.rows.begin() + std::ptrdiff_t(first));
    }
    auto test = std::make_shared<skyroads::Pack>(skyroads::Pack::create("Playtest"));
    test->add_map(std::move(road), pack_.maps[index_].name, pack_.maps[index_].look);
    std::map<std::string, skyroads::PictureArchive> pictures;
    if (auto picture = looks_.picture(pack_, pack_.maps[index_])) {
        pictures.emplace(test->maps.front().id, std::move(*picture));
    }
    LaunchTarget target{base_provider_, store_.root() / "editor" / "playtest", "Playtest", nullptr, {}};
    std::filesystem::create_directories(target.data_dir);
    SessionRequest request;
    request.pack = test;
    request.pack_pictures = std::move(pictures);
    request.start_road = 1;
    request.playtest = true;
    platform_.set_ui_capture(false);
    platform_.set_touch_pointer_mode(false);
    run_game_session(std::move(request), platform_, settings_, target);
    platform_.set_touch_pointer_mode(true);
    platform_.set_ui_capture(true);
    platform_.set_window_title(pack_.details.name + " - " + pack_.maps[index_].name + " - SkyRoads Definitive");
    view_->set_status("Played from row " + std::to_string(from_row));
}

void EditorSession::update_preview(bool needed) {
    // (The touch layout has no preview pane: only 3D editing needs it.)
    if ((!view_->preview_active() || view_->preview_rect().w <= 0) && !needed) return;
    const auto& document = view_->document();
    if (mesh_revision_ != document.revision() || !preview_.ready()) {
        const skyroads::DecodedRoadLevel level = pack_map_level(document.road(), index_);
        std::shared_ptr<const skyroads::GameplayVisualAssets> art;
        try {
            art = looks_.visuals(resources_->visuals(), pack_, pack_.maps[index_]);
        } catch (const std::exception& error) {
            SDL_Log("background of %s: %s", pack_.maps[index_].name.c_str(), error.what());
        }
        preview_.set_level(*resources_, pack_scene_tag(pack_.maps[index_].look.world), level, art);
        mesh_revision_ = document.revision();
    }
}

void EditorSession::draw(double t) {
    int w = 0;
    int h = 0;
    platform_.window_pixel_size(w, h);
    density_ = platform_.window_pixel_density();
    const WindowCanvas size = window_canvas(w, h, 640, 400);
    canvas_scale_ = size.scale;
    const int cw = size.width;
    const int ch = size.height;
    // After a finger: the touch layout, every key's work on a button.
    const int target = int(platform_.touch_target_points() * density_ / canvas_scale_);
    view_->set_touch(platform_.touch_input(), target);
    chooser_.set_touch(platform_.touch_input(), target);
    if (canvas_.width() != cw || canvas_.height() != ch) {
        canvas_.resize(cw, ch);
        view_->layout(cw, ch);
    }
    view_->draw(canvas_, t);
    if (const skyroads::UiRect f = view_->text_field_rect(); f.w > 0 && f != text_area_) {
        // An on-screen keyboard keeps the field being typed into in view.
        text_area_ = f;
        const float k = canvas_scale_ / density_;  // canvas pixels -> window points
        platform_.set_text_input_area(int(f.x * k), int(f.y * k), int(f.w * k), int(f.h * k));
    }
    if (chooser_.active()) {
        // The 3D preview is composited over the canvas: it pauses while
        // the chooser is open over it.
        chooser_.draw(canvas_, {0, 0, cw, ch}, t,
                      [this](const skyroads::PictureKey& key) { return pictures_.get(key); });
        platform_.present_canvas(canvas_.pixels(), cw, ch, canvas_.version());
        return;
    }
    view_->set_pixel_aspect_vga(settings_.pixel_aspect == skyroads::ProductPixelAspect::VgaCorrected4x3);
    if (view_->view3d()) {
        // 3D editing: the road through the game's own renderer fills the
        // editing area, with the cursor, selection and hover outlined.
        update_preview(true);
        const skyroads::UiRect r = view_->view3d_rect();
        if (preview_.ready() && r.w > 0 && r.h > 0) {
            if (overlay_.width() != r.w || overlay_.height() != r.h) overlay_.resize(r.w, r.h);
            view_->draw_overlay3d(overlay_, t);
            preview_.present_view(platform_, canvas_, r, view_->camera_row(), &overlay_);
            return;
        }
    }
    update_preview();
    if (view_->preview_active() && preview_.ready() && view_->preview_rect().w > 0) {
        preview_.present(platform_, canvas_, view_->preview_rect(),
                         double(view_->focus_row()), view_->focus_lane() * 7.0);
    } else {
        platform_.present_canvas(canvas_.pixels(), cw, ch, canvas_.version());
    }
}

} // namespace shell
