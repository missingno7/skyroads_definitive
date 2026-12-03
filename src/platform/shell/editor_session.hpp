// The track editor on one of your packs.
#pragma once

#include "road_preview.hpp"

namespace shell {

// The track editor on one of your packs: it edits one map at a time
// (Alt+PgUp/PgDn moves to the previous/next map), in the top-down grid or in
// 3D (F7), and Save writes the map back into the pack. Original games are
// never edited; their roads are copied into a pack first.
class EditorSession {
public:
    EditorSession(const ProductOptions& options,
                  ProductPlatform& platform,
                  skyroads::Settings& settings,
                  SessionHooks& hooks,
                  skyroads::UserDataStore& store,
                  skyroads::GameLibrary& library,
                  const skyroads::LibraryEntry& entry,
                  std::size_t map_index)
        : options_(options), platform_(platform), settings_(settings),
          hooks_(hooks), store_(store), library_(library) {
        if (!entry.own_pack()) throw std::runtime_error("only your own packs can be edited");
        if (!entry.provider) throw std::runtime_error("the pack's base game is missing");
        folder_ = entry.pack_folder;
        pack_ = skyroads::Pack::load(folder_);
        if (pack_.maps.empty()) throw std::runtime_error("the pack has no maps");
        base_provider_ = entry.provider;
        skyroads::ProviderAssetReader reader(base_provider_);
        resources_ = std::make_unique<skyroads::ProductResources>(
            skyroads::ProductResources::load(reader));
        open_map(std::min(map_index, pack_.maps.size() - 1));
    }

    // The map shown when the editor closed (0-based).
    std::size_t current_map() const { return index_; }

    // Returns false if the application should quit.
    bool run() {
        platform_.set_ui_capture(true);
        // One finger draws; two fingers scroll and zoom (until the editor closes).
        struct PointerMode {
            ProductPlatform& p;
            explicit PointerMode(ProductPlatform& platform) : p(platform) { p.set_touch_pointer_mode(true); }
            ~PointerMode() { p.set_touch_pointer_mode(false); }
        } pointer_mode(platform_);
        const std::uint64_t start = SDL_GetTicksNS();
        std::uint64_t last_input = start;
        std::uint64_t next_draw = start;
        std::uint64_t next_preview = start;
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
            // after input, otherwise 30 (the cursor's pulse), 10 after half a
            // minute. The 3D preview flying along the road is presented 60
            // times a second over the page as last drawn.
            const std::uint64_t now = SDL_GetTicksNS();
            if (input) last_input = now;
            const std::uint64_t idle = now - last_input;
            const bool moving = view_->preview_active() && !view_->view3d();
            const std::uint64_t interval =
                idle < UINT64_C(500000000)    ? UINT64_C(16000000)
                : idle < UINT64_C(30000000000) ? UINT64_C(1000000000) / 30
                                               : UINT64_C(1000000000) / 10;
            if (now >= next_draw) {
                next_draw = now + interval;
                next_preview = now + UINT64_C(16000000);
                draw((now - start) / 1e9);
                if (!options_.capture_frame.empty() && platform_.capture_written()) return false;
            } else if (moving && now >= next_preview) {
                next_preview = now + UINT64_C(16000000);
                draw((now - start) / 1e9, false);
            }
            SDL_Delay(4);
        }
    }

private:
    void open_map(std::size_t index) {
        if (view_) stash_current();
        index_ = std::min(index, pack_.maps.size() - 1);
        const auto it = edited_.find(index_);
        skyroads::EditorDocument document(it != edited_.end() ? it->second.road : pack_.maps[index_].road);
        if (it != edited_.end()) document = std::move(it->second.document);
        edited_.erase(index_);
        for (const auto& e : library_.entries()) {
            if (!e.source.empty() && !e.own_pack()) document.protect_path(e.source);
        }
        if (!view_) {
            view_ = std::make_unique<skyroads::EditorView>(std::move(document));
            view_->set_preview_active(true);
        } else {
            view_->set_document(std::move(document));
        }
        show_title();
        view_->set_map_neighbours(index_ > 0, index_ + 1 < pack_.maps.size());
        view_->set_background_label(background_label());
        mesh_revision_ = ~std::uint64_t(0);
    }

    void show_title() {
        const std::string title = pack_.details.name + " - " + pack_.maps[index_].name;
        view_->set_title(title + "  (" + std::to_string(index_ + 1) + " of " +
                         std::to_string(pack_.maps.size()) + ")");
        platform_.set_window_title(title + " - SkyRoads Definitive");
    }

    // Keeps the open map's unsaved edits (and undo history) while another
    // map is shown.
    void stash_current() {
        if (view_ && view_->document().dirty()) {
            edited_[index_] = {view_->document().road(), view_->document()};
        }
    }

    bool dirty() const {
        return view_->document().dirty() || !edited_.empty();
    }

    // The map's background in words, for the level panel.
    std::string background_label() const {
        const skyroads::PackLook& look = pack_.maps[index_].look;
        if (!look.image.empty()) return "own picture";
        std::string label = "world " + std::to_string(look.world + 1);
        if (!look.game.empty() && look.game != pack_.details.base_edition) {
            for (const auto& e : library_.entries()) {
                if (!e.pack && e.report.profile && e.report.profile->id == look.game) {
                    label += ", " + e.subtitle;
                    break;
                }
            }
        }
        return label;
    }

    void open_background_chooser() {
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
                      !map.look.image.empty(), "own:" + pack_.details.id + ":" + map.id);
    }

    // Applies a background choice to the open map and stores it in the
    // pack at once (only the pack's settings: unsaved road edits stay
    // unsaved).
    void background_chosen(const skyroads::BackgroundChoice& choice) {
        using K = skyroads::BackgroundChoice::Kind;
        if (choice.kind == K::OwnPicture) {
            platform_.ask_open_file("bg:" + pack_.maps[index_].id, "PNG picture", "png");
            return;
        }
        if (choice.kind != K::World) return;
        pack_.clear_map_picture(index_);
        pictures_.forget("own:" + pack_.details.id + ":" + pack_.maps[index_].id);
        skyroads::PackLook& look = pack_.maps[index_].look;
        look.world = std::clamp(choice.world, 0, skyroads::kPackWorlds - 1);
        look.game = choice.edition == pack_.details.base_edition ? std::string() : choice.edition;
        store_background();
    }

    void picture_chosen(const ProductPlatform::FileChoice& choice) {
        if (choice.path.empty() || choice.tag.rfind("bg:", 0) != 0) return;
        const std::string map_id = choice.tag.substr(3);
        try {
            std::ifstream in(std::filesystem::u8path(choice.path), std::ios::binary);
            std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
            (void)skyroads::world_from_image(skyroads::decode_png(bytes));  // must work as a background
            for (std::size_t k = 0; k < pack_.maps.size(); ++k) {
                if (pack_.maps[k].id != map_id) continue;
                pack_.set_map_picture(k, std::move(bytes));
                pictures_.forget("own:" + pack_.details.id + ":" + map_id);
                break;
            }
            store_background();
        } catch (const std::exception& error) {
            SDL_Log("background picture: %s", error.what());
            view_->set_status("That picture couldn't be used.", true);
        }
    }

    void store_background() {
        // Only the manifest and pictures change; the map files on disk keep
        // their saved roads (edits in the editor stay unsaved).
        try {
            pack_.save(folder_);
        } catch (const std::exception& error) {
            // (Nothing on disk changed: the pack is checked before writing.)
            SDL_Log("background: %s", error.what());
            view_->set_status("The background couldn't be stored: " + std::string(error.what()), true);
            return;
        }
        view_->set_background_label(background_label());
        mesh_revision_ = ~std::uint64_t(0);
        view_->set_status("Background set");
    }

    // Writes the open map (and any other edited map) into the pack.
    void save_all() {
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
        view_->set_status("Saved to " + pack_.details.name);
    }

    static skyroads::EditorInput::Key map_key(int scancode, char& ch) {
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

    float to_canvas(float points) const { return points * density_ / canvas_scale_; }

    bool dispatch(const UiEvent& e) {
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
            // "cancel": a second finger landed, so the press began a scroll.
            in = skyroads::EditorInput::pointer(e.text == "cancel" ? skyroads::EditorInput::Kind::PointerCancel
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

    bool perform(const skyroads::EditorCommand& command) {
        using C = skyroads::EditorCommand::Kind;
        try {
            switch (command.kind) {
            case C::None: return true;
            case C::Quit: {
                if (!dirty()) return false;
                skyroads::MenuView menu;
                menu.set_title("UNSAVED CHANGES");
                menu.set_subtitle(pack_.details.name);
                menu.set_actions({"Save", "Discard", "Cancel"});
                const int choice = platform_.run_menu(menu, false);
                platform_.set_ui_capture(true);
                if (choice == 0) {
                    save_all();
                    return false;
                }
                return choice != 1;  // Discard leaves; Cancel stays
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

    // Plays the map as it is now (saved or not), from a row.
    void playtest(std::size_t from_row) {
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
        ProductOptions options = options_;
        options.pack = test;
        options.pack_pictures = std::move(pictures);
        options.start_road = 1;
        options.playtest = true;
        options.capture_frame.clear();
        platform_.set_ui_capture(false);
        platform_.set_touch_pointer_mode(false);
        run_game_session(options, platform_, settings_, hooks_, target);
        platform_.set_touch_pointer_mode(true);
        platform_.set_ui_capture(true);
        platform_.set_window_title(pack_.details.name + " - " + pack_.maps[index_].name + " - SkyRoads Definitive");
        view_->set_status("Playtest finished (from row " + std::to_string(from_row) + ")");
    }

    void update_preview(bool needed = false) {
        // (The touch layout has no preview pane: only 3D editing needs it.)
        if ((!view_->preview_active() || view_->preview_rect().w <= 0) && !needed) return;
        const auto& document = view_->document();
        if (mesh_revision_ != document.revision() || !preview_.ready()) {
            const skyroads::RoadDocument& road = document.road();
            skyroads::DecodedRoadLevel level;
            level.archive_index = index_ + 1;
            level.config = road.config;
            level.palette = road.palette;
            level.rows = road.rows;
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

    // `page` false: only the moving 3D preview is new; the page is
    // presented as last drawn.
    void draw(double t, bool page = true) {
        int w = 0;
        int h = 0;
        platform_.window_pixel_size(w, h);
        density_ = platform_.window_pixel_density();
        canvas_scale_ = w > 2400 ? 2.0f : 1.0f;
        const int cw = std::max(640, int(w / canvas_scale_));
        const int ch = std::max(400, int(h / canvas_scale_));
        // After a finger: the touch layout, every key's work on a button.
        const int target = int(platform_.touch_target_points() * density_ / canvas_scale_);
        view_->set_touch(platform_.touch_input(), target);
        chooser_.set_touch(platform_.touch_input(), target);
        if (canvas_.width() != cw || canvas_.height() != ch) {
            canvas_.resize(cw, ch);
            view_->layout(cw, ch);
            page = true;  // a resized canvas is empty
        }
        if (page) view_->draw(canvas_, t);
        if (const skyroads::UiRect f = view_->text_field_rect(); f.w > 0 && f != text_area_) {
            // An on-screen keyboard keeps the field being typed into in view.
            text_area_ = f;
            const float k = canvas_scale_ / density_;  // canvas pixels -> window points
            platform_.set_text_input_area(int(f.x * k), int(f.y * k), int(f.w * k), int(f.h * k));
        }
        if (chooser_.active()) {
            // The 3D preview is composited over the canvas: it pauses while
            // the chooser is open over it.
            if (page) {
                chooser_.draw(canvas_, {0, 0, cw, ch}, t,
                              [this](const std::string& key) { return pictures_.get(key); });
            }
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

    struct Edited {
        skyroads::RoadDocument road;
        skyroads::EditorDocument document;
    };

    const ProductOptions& options_;
    ProductPlatform& platform_;
    skyroads::Settings& settings_;
    SessionHooks& hooks_;
    skyroads::UserDataStore& store_;
    skyroads::GameLibrary& library_;
    std::filesystem::path folder_;
    skyroads::Pack pack_;
    std::shared_ptr<const skyroads::AssetProvider> base_provider_;
    std::unique_ptr<skyroads::ProductResources> resources_;
    std::map<std::size_t, Edited> edited_;
    LookResolver looks_{library_};
    BackgroundPictures pictures_{library_};
    skyroads::BackgroundChooser chooser_;
    skyroads::UiCanvas overlay_;
    std::unique_ptr<skyroads::EditorView> view_;
    std::size_t index_ = 0;
    bool text_input_ = false;
    skyroads::UiRect text_area_{};
    skyroads::UiCanvas canvas_;
    float density_ = 1.0f;
    float canvas_scale_ = 1.0f;
    float last_pointer_x_ = 0;
    float last_pointer_y_ = 0;
    float scroll_rest_x_ = 0, scroll_rest_y_ = 0;  // two-finger scroll not yet a whole row
    float zoom_rest_ = 0;                          // pinch not yet a whole zoom step
    std::uint64_t mesh_revision_ = ~std::uint64_t(0);
    RoadPreview preview_;
};

std::vector<std::filesystem::path> default_library_roots(
    const ProductOptions& options,
    const std::filesystem::path& user_root) {
    std::vector<std::filesystem::path> roots;
    auto add = [&](const std::filesystem::path& p) {
        std::error_code ec;
        const auto canonical = std::filesystem::weakly_canonical(p, ec);
        const auto key = ec ? p : canonical;
        for (const auto& r : roots) {
            if (r == key) return;
        }
        roots.push_back(key);
    };
    for (const auto& dir : options.library_dirs) add(dir);
    if (!options.library_dirs.empty()) return roots;
    if (const char* base = SDL_GetBasePath()) {
        add(std::filesystem::path(base) / "games");
    }
    add(std::filesystem::current_path() / "games");
#if defined(__ANDROID__)
    // App-specific external storage is user-reachable over USB/file managers
    // without extra permissions: Android/data/<app id>/files/games.
    if (const char* external = SDL_GetAndroidExternalStoragePath()) {
        std::error_code ec_android;
        std::filesystem::create_directories(
            std::filesystem::path(external) / "games", ec_android);
        add(std::filesystem::path(external) / "games");
    }
#endif
    const auto user_games = user_root / "games";
    std::error_code ec;
    std::filesystem::create_directories(user_games, ec);
    add(user_games);
    return roots;
}

} // namespace shell
