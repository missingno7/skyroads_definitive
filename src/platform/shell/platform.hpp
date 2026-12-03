// The window, GL context, input, presentation and native dialogs.
#pragma once

#include "audio_output.hpp"
#include "settings_menu.hpp"
#include "touch_gestures.hpp"

namespace shell {

struct UiEvent {
    // Scroll: content dragged by a finger (x, y = how far it moves with the
    // finger, window points). Zoom: two fingers spreading (x, y = centre,
    // amount = factor). Touch taps arrive as Click/Release, long presses as
    // right clicks.
    enum class Kind { Key, Click, Release, Motion, Wheel, Text, DropFile, Scroll, Zoom } kind;
    int code = 0;      // scancode or mouse button
    float x = 0;       // pointer position (window points) or wheel delta
    float y = 0;
    std::string text;  // text input, dropped path, "repeat", or "cancel" (Release)
    int clicks = 1;    // mouse button events: 2 = double click
    float amount = 0;  // Zoom factor
    bool touch = false;  // made by a finger (screens may show touch labels)
};

class ProductPlatform {
public:
    // `settings` is the player's one settings record; `settings_changed`
    // runs after every change to it (it is saved there).
    ProductPlatform(
        bool hidden, bool smoke,
        std::string capture_frame,
        skyroads::Settings& settings,
        std::function<void()> settings_changed,
        std::function<void(bool)> suspension_changed)
        : smoke_(smoke),
          capture_frame_(std::move(capture_frame)),
          settings_(&settings),
          settings_changed_(std::move(settings_changed)),
          suspension_changed_(std::move(suspension_changed)) {
        SDL_Log(
            "SkyRoads Definitive presentation=%s widescreen=%d interpolation=%d",
            settings_->presentation ==
                    skyroads::ProductPresentationMode::EnhancedGeometry
                ? "enhanced"
                : "faithful",
            settings_->widescreen ? 1 : 0,
            settings_->interpolation ? 1 : 0);
        if (!SDL_GL_SetAttribute(
                SDL_GL_CONTEXT_PROFILE_MASK,
                SDL_GL_CONTEXT_PROFILE_ES) ||
            !SDL_GL_SetAttribute(
                SDL_GL_CONTEXT_MAJOR_VERSION, 3) ||
            !SDL_GL_SetAttribute(
                SDL_GL_CONTEXT_MINOR_VERSION, 0) ||
            !SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1) ||
            !SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16)) {
            fail_sdl("SDL_GL_SetAttribute");
        }
        const SDL_WindowFlags flags =
            SDL_WINDOW_OPENGL |
            SDL_WINDOW_RESIZABLE |
            (hidden ? SDL_WINDOW_HIDDEN : 0);
        window_ = SDL_CreateWindow("SkyRoads Definitive", 1280, 800, flags);
        if (window_ == nullptr) {
            fail_sdl("SDL_CreateWindow");
        }
        // Fullscreen is borderless at the desktop resolution (no mode
        // change); hidden and smoke runs always stay windowed.
        SDL_SetWindowFullscreenMode(window_, nullptr);
        window_locked_ = hidden || smoke;
        create_context(false);
        display_refresh_hz_ = detect_display_refresh_hz();
        apply_settings();
        if (!SDL_AddEventWatch(
                &ProductPlatform::lifecycle_watch, this)) {
            fail_sdl("SDL_AddEventWatch");
        }
        watch_installed_ = true;
        int gamepad_count = 0;
        SDL_JoystickID* gamepad_ids =
            SDL_GetGamepads(&gamepad_count);
        if (gamepad_ids != nullptr) {
            for (int index = 0; index < gamepad_count; ++index) {
                open_gamepad(gamepad_ids[index]);
            }
            SDL_free(gamepad_ids);
        } else {
            // A controller is optional. Hotplug events can still add one
            // later if initial enumeration is unavailable.
            SDL_ClearError();
        }
        next_tick_ns_ = SDL_GetTicksNS();
        next_render_ns_ = next_tick_ns_;
    }

    ~ProductPlatform() {
        trace("platform-destroy-begin");
        if (watch_installed_) {
            SDL_RemoveEventWatch(
                &ProductPlatform::lifecycle_watch, this);
        }
        for (const OpenGamepad& gamepad : gamepads_) {
            SDL_CloseGamepad(gamepad.handle);
        }
        gamepads_.clear();
        destroy_context();
        trace("platform-context-destroyed");
        if (window_ != nullptr) {
            SDL_DestroyWindow(window_);
        }
        trace("platform-window-destroyed");
    }

    ProductPlatform(const ProductPlatform&) = delete;
    ProductPlatform& operator=(const ProductPlatform&) = delete;

    skyroads::ProductSemanticInput& input() {
        return input_;
    }


    // --capture-frame: once the frame is saved the run is over, wherever it
    // is (a game session, the launcher, the editor, the replay player).
    bool quitting() const { return quitting_ || (!capture_frame_.empty() && capture_written_); }

    bool smoke() const { return smoke_; }

    bool enhanced_presentation() const {
        return settings_->presentation ==
            skyroads::ProductPresentationMode::EnhancedGeometry;
    }

    std::uint64_t context_generation() const {
        return renderer_.context_generation();
    }

    std::size_t mesh_upload_count() const {
        return renderer_.mesh_upload_count();
    }

    void set_gameplay_active(bool active) {
        if (active && !gameplay_active_) {
            reset_performance_metrics();
            display_refresh_hz_ = detect_display_refresh_hz();
            next_render_ns_ = SDL_GetTicksNS();
        }
        gameplay_active_ = active;
        if (!active) {
            release_all_touches();
            has_last_gameplay_ = false;
            last_mesh_.reset();
        }
    }

    void pump_events() {
        release_due_touch_actions();
        push_gestures(gestures_.tick(now_ms()));
        apply_lifecycle_requests();
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_TERMINATING:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                release_all_touches();
                quitting_ = true;
                break;
            case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
            case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
                // The system may change it too (e.g. a window manager key).
                if (!window_locked_ &&
                    settings_->fullscreen !=
                        (event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN)) {
                    settings_->fullscreen = !settings_->fullscreen;
                    notify_settings_changed();
                }
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                input_.release_source(
                    ProductInputSource::Keyboard);
                input_.release_source(
                    ProductInputSource::Gamepad);
                release_all_touches();
                break;
            case SDL_EVENT_DROP_FILE:
                if (event.drop.data != nullptr) {
                    push_ui_event(
                        {UiEvent::Kind::DropFile, 0, 0, 0,
                         event.drop.data, 0});
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                touch_input_ = false;
                push_ui_event(
                    {UiEvent::Kind::Click, int(event.button.button),
                     event.button.x, event.button.y, {},
                     int(event.button.clicks)});
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                push_ui_event(
                    {UiEvent::Kind::Release, int(event.button.button),
                     event.button.x, event.button.y, {},
                     int(event.button.clicks)});
                break;
            case SDL_EVENT_MOUSE_MOTION:
                push_ui_event(
                    {UiEvent::Kind::Motion,
                     (event.motion.state & SDL_BUTTON_LMASK) ? 1
                     : (event.motion.state & SDL_BUTTON_RMASK) ? 3
                     : (event.motion.state & SDL_BUTTON_MMASK) ? 2 : 0,
                     event.motion.x, event.motion.y, {}, 0});
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                push_ui_event(
                    {UiEvent::Kind::Wheel, 0,
                     event.wheel.x, event.wheel.y, {}, 0});
                break;
            case SDL_EVENT_TEXT_INPUT:
                if (event.text.text != nullptr) {
                    push_ui_event(
                        {UiEvent::Kind::Text, 0, 0, 0, event.text.text, 0});
                }
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
                if (is_fullscreen_key(event.key)) {
                    // Not seen by the game or the UI (Enter would confirm).
                    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
                        toggle_fullscreen();
                    }
                    break;
                }
                if (event.type == SDL_EVENT_KEY_DOWN) {
                    push_ui_event(
                        {UiEvent::Kind::Key,
                         int(event.key.scancode), 0, 0,
                         event.key.repeat ? "repeat" : "", 0});
                }
                {
                    handle_key(
                        event.key.scancode,
                        event.type == SDL_EVENT_KEY_DOWN,
                        event.key.repeat);
                }
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP:
                handle_gamepad_button(
                    event.gbutton.button,
                    event.type ==
                        SDL_EVENT_GAMEPAD_BUTTON_DOWN);
                break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                handle_gamepad_axis(
                    event.gaxis.axis, event.gaxis.value);
                break;
            case SDL_EVENT_GAMEPAD_ADDED:
                open_gamepad(event.gdevice.which);
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                close_gamepad(event.gdevice.which);
                break;
            case SDL_EVENT_FINGER_DOWN:
                handle_touch_down(
                    event.tfinger.fingerID,
                    event.tfinger.x,
                    event.tfinger.y);
                break;
            case SDL_EVENT_FINGER_MOTION:
                handle_touch_move(
                    event.tfinger.fingerID,
                    event.tfinger.x,
                    event.tfinger.y);
                break;
            case SDL_EVENT_FINGER_UP:
                handle_touch_up(
                    event.tfinger.fingerID,
                    event.tfinger.x,
                    event.tfinger.y);
                break;
            case SDL_EVENT_FINGER_CANCELED:
                handle_touch_cancel(event.tfinger.fingerID);
                break;
            default:
                break;
            }
        }
        apply_lifecycle_requests();
        release_due_touch_actions();
        push_gestures(gestures_.tick(now_ms()));
    }

    // A screen is gliding after a flick (it should keep pumping and redrawing).
    bool touch_active() const { return gestures_.active(); }
    // The latest pointer input came from a finger.
    bool touch_input() const { return touch_input_; }
    // The usual smallest comfortable touch target, 48 dp, in window points.
    float touch_target_points() const { return 48.0f * points_per_dp(); }
    // A drawing canvas (the road editor): one finger is a held left button,
    // two fingers scroll and zoom. Otherwise a drag scrolls.
    void set_touch_pointer_mode(bool on) { gestures_.set_pointer_mode(on); }

    // Generic UI event queue for the library browser and editor. Gameplay
    // input continues to flow through the semantic input state.
    std::vector<UiEvent> take_ui_events() {
        std::vector<UiEvent> out;
        out.swap(ui_events_);
        return out;
    }
    void set_ui_capture(bool capture) {
        if (capture != ui_capture_) {
            // Fingers down now belong to the other mode; start both afresh.
            release_all_touches();
            gestures_.cancel_all();
        }
        ui_capture_ = capture;
        if (!capture) ui_events_.clear();
    }

    void window_pixel_size(int& width, int& height) const {
        if (!SDL_GetWindowSizeInPixels(window_, &width, &height)) {
            fail_sdl("SDL_GetWindowSizeInPixels");
        }
    }

    float window_pixel_density() const {
        const float d = SDL_GetWindowPixelDensity(window_);
        return d > 0.0f ? d : 1.0f;
    }

    void set_text_input(bool enabled) {
        if (enabled) SDL_StartTextInput(window_);
        else SDL_StopTextInput(window_);
    }
    // Where the text being typed is (window points): an on-screen keyboard
    // keeps it in view.
    void set_text_input_area(int x, int y, int w, int h) {
        const SDL_Rect area{x, y, w, h};
        SDL_SetTextInputArea(window_, &area, 0);
    }

    const skyroads::Settings& settings() const { return *settings_; }
    // Alt+Enter / F11: borderless fullscreen and back; remembered.
    void toggle_fullscreen() {
        if (window_locked_) return;
        settings_->fullscreen = !settings_->fullscreen;
        apply_fullscreen();
        notify_settings_changed();
    }
    // Applies one item of the settings list, then saves.
    void apply_setting(const skyroads::SettingItem& item) {
        skyroads::apply_setting_item(item, *settings_);
        apply_settings();
        next_render_ns_ = SDL_GetTicksNS();
        notify_settings_changed();
    }
    double display_refresh_hz() const { return display_refresh_hz_; }
    // After the settings record was changed from outside the list (the
    // original settings screen's sound switch).
    void notify_settings_changed() {
        if (settings_changed_) settings_changed_();
    }

    void set_window_title(const std::string& title) {
        SDL_SetWindowTitle(window_, title.c_str());
    }

    // `version`: UiCanvas::version (0 = unknown, uploaded every time).
    void present_canvas(const std::vector<uint8_t>& rgba,
                        int width, int height, std::uint64_t version = 0) {
        if (suspended_) return;
        make_current();
        int out_w = 0;
        int out_h = 0;
        window_pixel_size(out_w, out_h);
        renderer_.draw_rgba_canvas(
            api_, rgba.data(), width, height, out_w, out_h, version);
        finish_present();
    }

    // Editor: full-window canvas plus a live enhanced 3D view confined to
    // `px,py,pw,ph` (window pixels, GL origin bottom-left).
    void present_canvas_with_preview(
        const std::vector<uint8_t>& rgba, int width, int height,
        int px, int py, int pw, int ph,
        const std::shared_ptr<const skyroads::ProductSceneMesh>& mesh,
        const skyroads::GameplayScene& previous,
        const skyroads::GameplayScene& current,
        double alpha,
        const skyroads::ProductEnhancedRasterLayers& layers,
        const skyroads::UiCanvas* overlay = nullptr, std::uint64_t canvas_version = 0) {
        if (suspended_) return;
        make_current();
        int out_w = 0;
        int out_h = 0;
        window_pixel_size(out_w, out_h);
        renderer_.draw_rgba_canvas(api_, rgba.data(), width, height, out_w, out_h, canvas_version);
        if (pw > 8 && ph > 8) {
            auto packet = skyroads::make_product_presentation_packet(
                mesh, previous, current, alpha,
                {pw, ph, skyroads::ProductPresentationMode::EnhancedGeometry,
                 settings_->pixel_aspect, true});
            for (auto* rect : {&packet.viewport.output, &packet.viewport.content,
                               &packet.viewport.central_logical}) {
                rect->x += px;
                rect->y += py;
            }
            api_.enable(skyroads::gles3::kScissorTest);
            api_.scissor(px, py, pw, ph);
            renderer_.draw_enhanced(api_, packet, layers);
            api_.disable(skyroads::gles3::kScissorTest);
            if (overlay != nullptr && overlay->width() > 0) {
                // Outlines over the 3D picture (transparent elsewhere).
                renderer_.draw_rgba_canvas_region(api_, overlay->pixels().data(), overlay->width(),
                                                  overlay->height(), px, py, pw, ph, true, overlay->version());
            }
        }
        finish_present();
    }

    void present_indexed(
        const skyroads::IndexedFrame& pixels,
        const skyroads::GameplayPalette& palette) {
        if (suspended_) return;
        make_current();
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSizeInPixels(
                window_, &width, &height)) {
            fail_sdl("SDL_GetWindowSizeInPixels");
        }
        // The original's menus and intro waits show one picture for long
        // stretches and used to present it 125 to 500 times a second. The
        // same picture, nothing presented since and nothing drawn over it, is
        // shown again only four times a second (in case the window needs it).
        const std::uint64_t now = SDL_GetTicksNS();
        const bool plain = panel_ == nullptr && !(gameplay_active_ && settings_->show_frame_rate) &&
                           capture_frame_.empty();
        if (plain && indexed_serial_ == present_serial_ && width == indexed_w_ && height == indexed_h_ &&
            now - indexed_at_ < UINT64_C(250000000) && pixels == indexed_pixels_ &&
            palette == indexed_palette_) {
            return;
        }
        const skyroads::ProductViewportLayout viewport =
            skyroads::make_product_viewport_layout({
                width, height,
                skyroads::ProductPresentationMode::FaithfulIndexed,
                settings_->pixel_aspect,
                false,
            });
        renderer_.draw_faithful_indexed(
            api_, pixels, palette, viewport);
        finish_present();
        indexed_serial_ = present_serial_;
        indexed_w_ = width;
        indexed_h_ = height;
        indexed_at_ = now;
        indexed_pixels_ = pixels;
        indexed_palette_ = palette;
    }

    void fade_indexed(
        const skyroads::ProductUiSurface& surface,
        bool fade_in,
        std::uint16_t logical_ticks = 18) {
        const std::size_t steps = smoke_
            ? 1u
            : std::max<std::size_t>(1u, logical_ticks);
        std::uint64_t next_step_ns = SDL_GetTicksNS();
        for (std::size_t step = 0;
             step <= steps && !quitting_; ++step) {
            // intro.c:fade_palette first quantizes Time to an integer
            // percentage and then performs signed component interpolation.
            // Keep both divisions: component*step/steps is observably
            // different during the first dark VGA frames.
            const int percentage = static_cast<int>(
                step * 100u / steps);
            skyroads::GameplayPalette palette =
                surface.palette;
            for (auto& color : palette) {
                auto interpolate = [fade_in, percentage](
                                       uint8_t component) {
                    const int first =
                        fade_in ? 0 : static_cast<int>(component);
                    const int second =
                        fade_in ? static_cast<int>(component) : 0;
                    return static_cast<uint8_t>(
                        first +
                        (second - first) * percentage / 100);
                };
                color.red = interpolate(color.red);
                color.green = interpolate(color.green);
                color.blue = interpolate(color.blue);
            }
            present_indexed(surface.pixels, palette);
            pump_events();
            if (!smoke_ && step != steps) {
                const std::uint64_t nanoseconds =
                    UINT64_C(1000000000) *
                    logical_ticks /
                    skyroads::kProductLogicalTicksPerSecond /
                    steps;
                next_step_ns += nanoseconds;
                while (!quitting_) {
                    const std::uint64_t now = SDL_GetTicksNS();
                    if (now >= next_step_ns) break;
                    const std::uint64_t remaining =
                        next_step_ns - now;
                    SDL_DelayNS(
                        std::min<std::uint64_t>(
                            remaining,
                            UINT64_C(2000000)));
                }
            }
        }
    }

    bool present_gameplay(
        const skyroads::IndexedFrame& pixels,
        const skyroads::GameplayPalette& palette,
        const std::shared_ptr<const skyroads::ProductSceneMesh>& mesh,
        const skyroads::GameplayScene& previous,
        const skyroads::GameplayScene& current,
        const skyroads::ProductEnhancedRasterLayers& raster_layers,
        double alpha, float palette_gain = 1.0f) {
        if (suspended_) return false;
        has_last_gameplay_ = true;
        last_mesh_ = mesh;
        last_previous_ = &previous;
        last_current_ = &current;
        last_layers_ = &raster_layers;
        last_alpha_ = alpha;
        last_indexed_ = pixels;
        last_palette_ = palette;
        last_palette_gain_ = palette_gain;
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSizeInPixels(
                window_, &width, &height)) {
            fail_sdl("SDL_GetWindowSizeInPixels");
        }
        // The enhanced policy has an exact compatibility point.  At the
        // original logical resolution it presents the deterministic indexed
        // raster, not a merely similar hardware-triangle reconstruction.
        if (skyroads::product_uses_faithful_indexed_compatibility({
                width,
                height,
                settings_->presentation,
                settings_->pixel_aspect,
                settings_->widescreen,
            })) {
            present_indexed(pixels, palette);
            note_performance_frame();
            return false;
        }
        make_current();
        const double effective_alpha =
            settings_->interpolation ? alpha : 1.0;
        auto packet =
            skyroads::make_product_presentation_packet(
                mesh, previous, current,
                effective_alpha,
                {
                    width, height,
                    skyroads::ProductPresentationMode::EnhancedGeometry,
                    settings_->pixel_aspect,
                    settings_->widescreen,
                });
        // Palette fades are presentation state. Keep the enhanced geometry
        // active while applying the exact palette supplied by the game.
        packet.sample.palette = palette;
        packet.sample.palette_gain = palette_gain;
        renderer_.draw_enhanced(api_, packet, raster_layers);
        if (!enhanced_gameplay_diagnostic_reported_) {
            SDL_Log(
                "enhanced gameplay renderer active "
                "size=%dx%d interpolation=%d",
                width, height, settings_->interpolation ? 1 : 0);
            enhanced_gameplay_diagnostic_reported_ = true;
        }
        finish_present();
        note_performance_frame();
        return true;
    }

    void present_enhanced_for_smoke(
        const std::shared_ptr<const skyroads::ProductSceneMesh>& mesh,
        const skyroads::GameplayScene& previous,
        const skyroads::GameplayScene& current,
        const skyroads::ProductEnhancedRasterLayers& raster_layers) {
        if (suspended_) return;
        make_current();
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSizeInPixels(
                window_, &width, &height)) {
            fail_sdl("SDL_GetWindowSizeInPixels");
        }
        const auto packet =
            skyroads::make_product_presentation_packet(
                mesh, previous, current, 0.5,
                {
                    width, height,
                    skyroads::ProductPresentationMode::EnhancedGeometry,
                    settings_->pixel_aspect,
                    true,
                });
        renderer_.draw_enhanced(api_, packet, raster_layers);
        finish_present();
    }

    void wait_until_next_outer_frame(
        const std::function<void(double)>& present) {
        if (smoke_) {
            pump_events();
            present(1.0);
            return;
        }
        note_gameplay_tick();
        constexpr std::uint64_t second =
            UINT64_C(1000000000);
        // One frame is one 36 Hz tick: five PIT periods of 6628/1193182 s,
        // kept as an exact rational number of nanoseconds.
        constexpr std::uint64_t numerator =
            second * skyroads::kPitPeriodsPerTick * skyroads::kPitDivisor;
        constexpr std::uint64_t denominator = skyroads::kPitInputHz;
        constexpr std::uint64_t frame_floor = numerator / denominator;
        constexpr std::uint64_t frame_remainder = numerator % denominator;
        const std::uint64_t start = next_tick_ns_;
        next_tick_ns_ += frame_floor;
        tick_remainder_ += frame_remainder;
        if (tick_remainder_ >= denominator) {
            ++next_tick_ns_;
            tick_remainder_ -= denominator;
        }
        while (!quitting_) {
            pump_events();
            const std::uint64_t now = SDL_GetTicksNS();
            if (now >= next_tick_ns_) break;
            if (enhanced_presentation()) {
                const double cap_hz =
                    skyroads::frame_limit_hz(
                        settings_->frame_limit,
                        display_refresh_hz_);
                if (cap_hz <= 0.0 || now >= next_render_ns_) {
                    const double alpha =
                        next_tick_ns_ <= start
                        ? 1.0
                        : std::clamp(
                            static_cast<double>(now - start) /
                                static_cast<double>(
                                    next_tick_ns_ - start),
                            0.0, 1.0);
                    present(alpha);
                    if (cap_hz <= 0.0) {
                        next_render_ns_ = SDL_GetTicksNS();
                        continue;
                    }
                    const std::uint64_t interval =
                        std::max<std::uint64_t>(
                            1u,
                            static_cast<std::uint64_t>(
                                std::llround(
                                    static_cast<double>(second) /
                                    cap_hz)));
                    do {
                        next_render_ns_ += interval;
                    } while (next_render_ns_ <= now);
                }
            }
            const std::uint64_t deadline =
                enhanced_presentation()
                ? std::min(next_tick_ns_, next_render_ns_)
                : next_tick_ns_;
            const std::uint64_t after_present = SDL_GetTicksNS();
            if (after_present >= deadline) continue;
            const std::uint64_t remaining = deadline - after_present;
            // Sleep to just before the deadline (SDL's timer is precise to
            // well under 0.2 ms), at most 4 ms so input is read often. It
            // used to sleep only while more than 2 ms remained and spin
            // through the rest: up to a third of a core at 165 Hz.
            if (remaining > kSpinNs) {
                SDL_DelayNS(std::min<std::uint64_t>(remaining - kSpinNs, UINT64_C(4000000)));
            }
        }
        const std::uint64_t now = SDL_GetTicksNS();
        if (now > next_tick_ns_ + frame_floor) {
            // A stalled window or debugger must not produce a catch-up burst.
            next_tick_ns_ = now;
            tick_remainder_ = 0;
            next_render_ns_ = now;
        }
        if (enhanced_presentation()) return;
        const double alpha =
            next_tick_ns_ <= start
            ? 1.0
            : std::clamp(
                static_cast<double>(now - start) /
                    static_cast<double>(next_tick_ns_ - start),
                0.0, 1.0);
        present(alpha);
    }

    // The settings list in a panel until Esc: over the running road (its
    // last picture stays underneath) or over an original menu screen
    // (`menu`). Frame pacing restarts afterwards.
    void open_settings(const skyroads::ProductUiSurface* menu = nullptr) {
        if (menu == nullptr && !has_last_gameplay_) return;
        settings_menu_ = menu;
        run_settings_panel();
        settings_menu_ = nullptr;
        resync_frame_clock();
    }

    void smoke_recreate_context() {
        if (!smoke_) {
            throw std::logic_error(
                "context recreation seam is smoke-only");
        }
        enter_background();
        enter_foreground();
    }

private:
    void apply_settings() {
        renderer_.set_crt_strength(skyroads::crt_strength(settings_->crt));
        renderer_.set_wide_background(settings_->wide_background);
        apply_fullscreen();
    }

    // The original menu screen under the settings panel (null: the road).
    const skyroads::ProductUiSurface* settings_menu_ = nullptr;
    // Last gameplay presentation: the settings panel redraws it
    // underneath its panel. Pointers refer to the gameplay video adapter's
    // members and are only used while gameplay is active.
    bool has_last_gameplay_ = false;
    std::shared_ptr<const skyroads::ProductSceneMesh> last_mesh_;
    const skyroads::GameplayScene* last_previous_ = nullptr;
    const skyroads::GameplayScene* last_current_ = nullptr;
    const skyroads::ProductEnhancedRasterLayers* last_layers_ = nullptr;
    double last_alpha_ = 1.0;
    skyroads::IndexedFrame last_indexed_{};
    skyroads::GameplayPalette last_palette_{};
    float last_palette_gain_ = 1.0f;

    void push_ui_event(UiEvent event) {
        if (ui_capture_) ui_events_.push_back(std::move(event));
    }
    std::vector<UiEvent> ui_events_;
    bool ui_capture_ = false;
    skyroads::TouchGestures gestures_;
#if defined(SDL_PLATFORM_ANDROID)
    bool touch_input_ = true;  // the latest pointer input was a finger (a phone starts so)
#else
    bool touch_input_ = false;  // the latest pointer input was a finger
#endif
    struct OpenGamepad {
        SDL_JoystickID id = 0;
        SDL_Gamepad* handle = nullptr;
    };

    void open_gamepad(SDL_JoystickID id) {
        const auto existing = std::find_if(
            gamepads_.begin(), gamepads_.end(),
            [id](const OpenGamepad& gamepad) {
                return gamepad.id == id;
            });
        if (existing != gamepads_.end()) return;
        SDL_Gamepad* handle = SDL_OpenGamepad(id);
        if (handle == nullptr) {
            SDL_ClearError();
            return;
        }
        gamepads_.push_back({id, handle});
    }

    void close_gamepad(SDL_JoystickID id) {
        const auto found = std::find_if(
            gamepads_.begin(), gamepads_.end(),
            [id](const OpenGamepad& gamepad) {
                return gamepad.id == id;
            });
        if (found == gamepads_.end()) return;
        SDL_CloseGamepad(found->handle);
        gamepads_.erase(found);
        input_.release_source(ProductInputSource::Gamepad);
    }

    static bool SDLCALL lifecycle_watch(
        void* userdata, SDL_Event* event) {
        ProductPlatform* self =
            static_cast<ProductPlatform*>(userdata);
        switch (event->type) {
        case SDL_EVENT_TERMINATING:
            self->terminate_requested_.store(
                true, std::memory_order_release);
            break;
        case SDL_EVENT_WILL_ENTER_BACKGROUND:
        case SDL_EVENT_DID_ENTER_BACKGROUND:
            self->background_requested_.store(
                true, std::memory_order_release);
            break;
        case SDL_EVENT_WILL_ENTER_FOREGROUND:
        case SDL_EVENT_DID_ENTER_FOREGROUND:
            self->foreground_requested_.store(
                true, std::memory_order_release);
            break;
        default:
            break;
        }
        return true;
    }

    void apply_lifecycle_requests() {
        if (terminate_requested_.exchange(
                false, std::memory_order_acq_rel)) {
            enter_background();
            quitting_ = true;
        }
        if (background_requested_.exchange(
                false, std::memory_order_acq_rel)) {
            enter_background();
        }
        if (foreground_requested_.exchange(
                false, std::memory_order_acq_rel) &&
            !quitting_) {
            enter_foreground();
        }
    }

    void enter_background() {
        if (suspended_) return;
        release_all_touches();
        suspended_ = true;
        suspension_changed_(true);
    }

    void enter_foreground() {
        if (!suspended_) return;
        recreate_context();
        // Discard elapsed wall time while the app was suspended.  The next
        // simulation deadline starts now; no burst of catch-up ticks can
        // occur after an Android foreground transition.
        next_tick_ns_ = SDL_GetTicksNS();
        next_render_ns_ = next_tick_ns_;
        tick_remainder_ = 0;
        suspended_ = false;
        suspension_changed_(false);
    }

    void create_context(bool lost) {
        context_ = SDL_GL_CreateContext(window_);
        if (context_ == nullptr) {
            fail_sdl("SDL_GL_CreateContext (OpenGL ES 3)");
        }
        make_current();
        if (!SDL_GL_SetSwapInterval(0)) {
            // The product owns both the recovered 30 Hz tick and the
            // independent enhanced presentation cadence.
            SDL_ClearError();
        }
        if (lost) {
            renderer_.abandon_lost_context();
        }
        renderer_.create_context_resources(api_);
        GLint major = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        if (major < 3) {
            throw std::runtime_error(
                "SDL created an OpenGL ES context older than 3.0");
        }
    }

    double detect_display_refresh_hz() const {
        if (window_ == nullptr) return 60.0;
        const SDL_DisplayID display =
            SDL_GetDisplayForWindow(window_);
        if (display == 0) {
            SDL_ClearError();
            return 60.0;
        }
        const SDL_DisplayMode* mode =
            SDL_GetCurrentDisplayMode(display);
        if (mode == nullptr) {
            SDL_ClearError();
            return 60.0;
        }
        if (mode->refresh_rate_numerator > 0 &&
            mode->refresh_rate_denominator > 0) {
            return static_cast<double>(
                       mode->refresh_rate_numerator) /
                static_cast<double>(
                    mode->refresh_rate_denominator);
        }
        return mode->refresh_rate > 1.0f
            ? static_cast<double>(mode->refresh_rate)
            : 60.0;
    }

    // "Show frame rate": frames and game ticks per second in the top left
    // corner while a road runs, in either display mode.
    void draw_frame_rate(int window_height) {
        const int fps = std::max(0, static_cast<int>(std::lround(measured_fps_)));
        const int tps_tenths = std::max(0, static_cast<int>(std::lround(measured_tps_ * 10.0)));
        const std::string frames = std::to_string(fps) + " fps";
        const std::string ticks =
            std::to_string(tps_tenths / 10) + "." + std::to_string(tps_tenths % 10) + " ticks/s";
        const int s = std::max(1, window_height / 300);
        const int pad = 4 * s;
        // The replay player steps the game itself: no ticks line there.
        const bool show_ticks = measured_tps_ > 0.0;
        const int w = pad * 2 + std::max(skyroads::UiCanvas::text_width(frames, s),
                                         show_ticks ? skyroads::UiCanvas::text_width(ticks, s) : 0);
        const int h = pad * 2 + 8 * s + (show_ticks ? 11 * s : 0);
        if (frame_rate_.width() != w || frame_rate_.height() != h) frame_rate_.resize(w, h);
        frame_rate_.clear(skyroads::rgb(0x0b0d26));
        frame_rate_.frame({0, 0, w, h}, skyroads::rgb(0x3fd0ff, 120), std::max(1, s / 2));
        frame_rate_.text(pad, pad, frames, skyroads::rgb(0xf2f2ff), s);
        if (show_ticks) frame_rate_.text(pad, pad + 11 * s, ticks, skyroads::rgb(0x8fa3c7), s);
    }

    void reset_performance_metrics() {
        performance_window_start_ns_ = SDL_GetTicksNS();
        performance_window_frames_ = 0;
        performance_window_ticks_ = 0;
        measured_fps_ = 0.0;
        measured_tps_ = 0.0;
    }

    void update_performance_metrics(std::uint64_t now) {
        if (performance_window_start_ns_ == 0) {
            performance_window_start_ns_ = now;
            return;
        }
        const std::uint64_t elapsed =
            now - performance_window_start_ns_;
        if (elapsed < UINT64_C(500000000)) return;
        measured_fps_ =
            static_cast<double>(performance_window_frames_) *
            1.0e9 / static_cast<double>(elapsed);
        measured_tps_ =
            static_cast<double>(performance_window_ticks_) *
            1.0e9 / static_cast<double>(elapsed);
        performance_window_start_ns_ = now;
        performance_window_frames_ = 0;
        performance_window_ticks_ = 0;
    }

    void note_performance_frame() {
        ++performance_window_frames_;
        update_performance_metrics(SDL_GetTicksNS());
    }

    void note_gameplay_tick() {
        ++performance_window_ticks_;
        update_performance_metrics(SDL_GetTicksNS());
    }

    void destroy_context() {
        if (context_ == nullptr) return;
        trace("context-destroy-begin");
        if (SDL_GL_MakeCurrent(window_, context_)) {
            glFinish();
            if (renderer_.ready()) {
                renderer_.destroy_context_resources(api_);
                // ANGLE may defer object deletion.  Complete that work while
                // the EGL surface/context are unquestionably live.
                glFinish();
            }
            trace("context-resources-destroyed");
        } else {
            // A genuinely lost platform context cannot accept deletion
            // commands.  The renderer's tested loss seam discards names.
            renderer_.abandon_lost_context();
            SDL_ClearError();
        }
        (void)SDL_GL_MakeCurrent(window_, nullptr);
        trace("context-unbound");
        SDL_GL_DestroyContext(context_);
        trace("context-handle-destroyed");
        context_ = nullptr;
    }

    void recreate_context() {
        if (context_ == nullptr) {
            create_context(false);
            return;
        }

        // Do not tear down ANGLE's last live context between generations.
        // In particular, that can race D3D11 backend work on Windows.  SDL
        // makes a newly-created context current, so create the replacement
        // while the old one is still current and share its object namespace
        // solely for the handoff.
        if (!SDL_GL_MakeCurrent(window_, context_)) {
            // Mobile platforms may invalidate the old handle while
            // backgrounded. There is no object namespace to hand off.
            const SDL_GLContext lost = context_;
            context_ = nullptr;
            renderer_.abandon_lost_context();
            SDL_ClearError();
            (void)SDL_GL_DestroyContext(lost);
            create_context(false);
            return;
        }
        glFinish();
        const SDL_GLContext previous = context_;
        if (!SDL_GL_SetAttribute(
                SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1)) {
            fail_sdl("SDL_GL_SetAttribute (share context)");
        }
        SDL_GLContext replacement =
            SDL_GL_CreateContext(window_);
        (void)SDL_GL_SetAttribute(
            SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
        if (replacement == nullptr) {
            fail_sdl("SDL_GL_CreateContext (replacement)");
        }
        context_ = replacement;
        if (!SDL_GL_SetSwapInterval(0)) {
            SDL_ClearError();
        }

        // The old object names belong to the previous renderer generation.
        // Drop them without issuing deletes through the new context, then
        // retire the old handle while the replacement keeps EGL/ANGLE alive.
        renderer_.abandon_lost_context();
        if (!SDL_GL_DestroyContext(previous)) {
            fail_sdl("SDL_GL_DestroyContext (previous)");
        }
        renderer_.create_context_resources(api_);

        GLint major = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        if (major < 3) {
            throw std::runtime_error(
                "replacement OpenGL ES context is older than 3.0");
        }
    }

    void make_current() {
        if (context_ == nullptr ||
            !SDL_GL_MakeCurrent(window_, context_)) {
            fail_sdl("SDL_GL_MakeCurrent");
        }
    }

    void finish_present() {
        int panel_w = 0;
        int panel_h = 0;
        window_pixel_size(panel_w, panel_h);
        if (panel_ != nullptr && panel_->width() > 0) {
            renderer_.draw_rgba_canvas_region(
                api_, panel_->pixels().data(), panel_->width(), panel_->height(),
                panel_x_, panel_h - panel_y_ - panel_->height(), 0, 0, false, panel_->version());
        }
        if (gameplay_active_ && settings_->show_frame_rate) {
            draw_frame_rate(panel_h);
            const int margin = std::max(4, panel_h / 90);
            renderer_.draw_rgba_canvas_region(
                api_, frame_rate_.pixels().data(), frame_rate_.width(), frame_rate_.height(),
                margin, panel_h - margin - frame_rate_.height());
        }
        const GLenum error = glGetError();
        if (error != GL_NO_ERROR) {
            throw std::runtime_error(
                "OpenGL ES presentation failed with error " +
                std::to_string(static_cast<unsigned>(error)));
        }
        if (!capture_frame_.empty() && !capture_written_ &&
            capture_skip_ > 0) {
            --capture_skip_;
        } else if (!capture_frame_.empty() && !capture_written_) {
            int width = 0;
            int height = 0;
            if (!SDL_GetWindowSizeInPixels(
                    window_, &width, &height)) {
                fail_sdl("SDL_GetWindowSizeInPixels");
            }
            std::vector<uint8_t> rgba(
                static_cast<std::size_t>(width) *
                static_cast<std::size_t>(height) * 4u);
            glReadPixels(
                0, 0, width, height,
                GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
            if (glGetError() != GL_NO_ERROR) {
                throw std::runtime_error(
                    "OpenGL ES frame capture failed");
            }
            std::ofstream output(
                capture_frame_,
                std::ios::binary | std::ios::trunc);
            if (!output) {
                throw std::runtime_error(
                    "cannot create frame capture: " +
                    capture_frame_);
            }
            output << "P6\n" << width << ' ' << height
                   << "\n255\n";
            for (int y = height - 1; y >= 0; --y) {
                const uint8_t* row = rgba.data() +
                    static_cast<std::size_t>(y) *
                    static_cast<std::size_t>(width) * 4u;
                for (int x = 0; x < width; ++x) {
                    output.write(
                        reinterpret_cast<const char*>(
                            row + static_cast<std::size_t>(x) * 4u),
                        3);
                }
            }
            if (!output) {
                throw std::runtime_error(
                    "cannot write complete frame capture");
            }
            capture_written_ = true;
        }
        SDL_GL_SwapWindow(window_);
        ++present_serial_;
        note_frame_stats();
    }

    // SKYROADS_FRAME_STATS=1: every five seconds the log gets the frame
    // rate and the spread of frame intervals (for pacing work).
    void note_frame_stats() {
        static const bool enabled = std::getenv("SKYROADS_FRAME_STATS") != nullptr;
        if (!enabled) return;
        const std::uint64_t now = SDL_GetTicksNS();
        if (stats_last_ != 0) stats_intervals_.push_back(now - stats_last_);
        stats_last_ = now;
        if (stats_start_ == 0) stats_start_ = now;
        if (now - stats_start_ < UINT64_C(5000000000) || stats_intervals_.empty()) return;
        std::vector<std::uint64_t> v = stats_intervals_;
        std::sort(v.begin(), v.end());
        double sum = 0;
        for (const auto x : v) sum += double(x);
        const auto ms = [](std::uint64_t ns) { return double(ns) / 1e6; };
        SDL_Log("frames %.1f/s  interval mean %.2f ms  p50 %.2f  p99 %.2f  max %.2f",
                double(v.size()) * 1e9 / double(now - stats_start_), sum / double(v.size()) / 1e6,
                ms(v[v.size() / 2]), ms(v[std::min(v.size() - 1, v.size() * 99 / 100)]), ms(v.back()));
        stats_intervals_.clear();
        stats_start_ = now;
    }

    static std::optional<ProductAction> keyboard_action(
        SDL_Scancode code) {
        switch (code) {
        case SDL_SCANCODE_UP:
        case SDL_SCANCODE_W:
            return ProductAction::Up;
        case SDL_SCANCODE_DOWN:
        case SDL_SCANCODE_S:
            return ProductAction::Down;
        case SDL_SCANCODE_LEFT:
        case SDL_SCANCODE_A:
            return ProductAction::Left;
        case SDL_SCANCODE_RIGHT:
        case SDL_SCANCODE_D:
            return ProductAction::Right;
        case SDL_SCANCODE_SPACE:
            return ProductAction::Jump;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
            return ProductAction::Confirm;
        case SDL_SCANCODE_ESCAPE:
            return ProductAction::Back;
        case SDL_SCANCODE_F1:
        case SDL_SCANCODE_TAB:
        case SDL_SCANCODE_P:
            return ProductAction::Overlay;
        default:
            return std::nullopt;
        }
    }

    static bool is_fullscreen_key(const SDL_KeyboardEvent& key) {
#if defined(SDL_PLATFORM_ANDROID)
        (void)key;
        return false;
#else
        if (key.scancode == SDL_SCANCODE_F11) return true;
        return (key.scancode == SDL_SCANCODE_RETURN || key.scancode == SDL_SCANCODE_KP_ENTER) &&
               (key.mod & SDL_KMOD_ALT) != 0;
#endif
    }

    void apply_fullscreen() {
#if !defined(SDL_PLATFORM_ANDROID)
        if (window_locked_ || window_ == nullptr) return;
        const bool now = (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
        if (now != settings_->fullscreen) SDL_SetWindowFullscreen(window_, settings_->fullscreen);
#endif
    }

    void handle_key(
        SDL_Scancode code, bool down, bool repeat) {
        const auto action = keyboard_action(code);
        if (!action || (repeat && down)) return;
        input_.set(
            ProductInputSource::Keyboard,
            *action, down);
    }

    void handle_gamepad_button(uint8_t button, bool down) {
        std::optional<ProductAction> action;
        switch (button) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP:
            action = ProductAction::Up;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
            action = ProductAction::Down;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
            action = ProductAction::Left;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
            action = ProductAction::Right;
            break;
        case SDL_GAMEPAD_BUTTON_SOUTH:
            action = gameplay_active_
                ? ProductAction::Jump
                : ProductAction::Confirm;
            break;
        case SDL_GAMEPAD_BUTTON_EAST:
            action = ProductAction::Back;
            break;
        case SDL_GAMEPAD_BUTTON_START:
            action = ProductAction::Overlay;
            break;
        case SDL_GAMEPAD_BUTTON_NORTH:
            action = ProductAction::Menu;
            break;
        default:
            break;
        }
        if (action) {
            input_.set(
                ProductInputSource::Gamepad,
                *action, down);
        }
    }

    void handle_gamepad_axis(uint8_t axis, Sint16 value) {
        constexpr Sint16 threshold = 12000;
        if (axis == SDL_GAMEPAD_AXIS_LEFTX) {
            input_.set(
                ProductInputSource::Gamepad,
                ProductAction::Left,
                value < -threshold);
            input_.set(
                ProductInputSource::Gamepad,
                ProductAction::Right,
                value > threshold);
        } else if (axis == SDL_GAMEPAD_AXIS_LEFTY) {
            input_.set(
                ProductInputSource::Gamepad,
                ProductAction::Up,
                value < -threshold);
            input_.set(
                ProductInputSource::Gamepad,
                ProductAction::Down,
                value > threshold);
        }
    }

    static std::uint64_t now_ms() { return SDL_GetTicksNS() / UINT64_C(1000000); }

    // Screens that take pointer input (ui_capture) get gestures; gameplay and
    // the original's own menus get AndroidTouchControls. SDL's mouse events
    // made from touches are off (launch.hpp), so a touch has one meaning.
    void handle_touch_down(
        SDL_FingerID finger, float x, float y) {
        touch_input_ = true;
        if (ui_capture_) {
            gestures_.set_dp(points_per_dp());
            float px = 0, py = 0;
            to_points(x, y, px, py);
            push_gestures(gestures_.down(static_cast<int64_t>(finger), px, py, now_ms()));
            return;
        }
        update_android_touch_overlay_bounds();
        apply_touch_changes(android_touch_.down(
            static_cast<int64_t>(finger), x, y,
            now_ms(), gameplay_active_));
    }

    void handle_touch_move(
        SDL_FingerID finger, float x, float y) {
        if (ui_capture_) {
            float px = 0, py = 0;
            to_points(x, y, px, py);
            push_gestures(gestures_.move(static_cast<int64_t>(finger), px, py, now_ms()));
            return;
        }
        apply_touch_changes(android_touch_.move(
            static_cast<int64_t>(finger), x, y,
            now_ms()));
    }

    void to_points(float nx, float ny, float& x, float& y) const {
        int w = 0, h = 0;
        SDL_GetWindowSize(window_, &w, &h);
        x = nx * float(w);
        y = ny * float(h);
    }

    // Window points per density-independent pixel (160 dpi), from the
    // display's content scale: about 2.6 on a phone, 1 on a plain desktop.
    float points_per_dp() const {
        const SDL_DisplayID display = SDL_GetDisplayForWindow(window_);
        float scale = display != 0 ? SDL_GetDisplayContentScale(display) : 1.0f;
        if (!(scale > 0.0f)) scale = 1.0f;
        float density = SDL_GetWindowPixelDensity(window_);
        if (!(density > 0.0f)) density = 1.0f;
        return scale / density;
    }

    void push_gestures(const std::vector<skyroads::TouchGesture>& gestures) {
        using G = skyroads::TouchGesture::Kind;
        for (const skyroads::TouchGesture& g : gestures) {
            UiEvent e{UiEvent::Kind::Motion, 0, g.x, g.y, {}, 0};
            e.touch = true;
            switch (g.kind) {
            case G::Tap:
            case G::LongPress: {
                const int button = g.kind == G::Tap ? 1 : 3;
                push_ui_event(e);
                e.kind = UiEvent::Kind::Click;
                e.code = button;
                e.clicks = g.kind == G::Tap ? g.taps : 1;
                push_ui_event(e);
                e.kind = UiEvent::Kind::Release;
                push_ui_event(e);
                break;
            }
            case G::Scroll:
                e.kind = UiEvent::Kind::Scroll;
                e.x = g.dx;
                e.y = g.dy;
                push_ui_event(e);
                break;
            case G::Zoom:
                e.kind = UiEvent::Kind::Zoom;
                e.amount = g.zoom;
                push_ui_event(e);
                break;
            case G::Press:
                push_ui_event(e);
                e.kind = UiEvent::Kind::Click;
                e.code = 1;
                e.clicks = 1;
                push_ui_event(e);
                break;
            case G::Drag:
                e.code = 1;  // left button held
                push_ui_event(e);
                break;
            case G::Lift:
                e.kind = UiEvent::Kind::Release;
                e.code = 1;
                push_ui_event(e);
                break;
            case G::Cancel:
                // A release that undoes the press (a second finger landed).
                e.kind = UiEvent::Kind::Release;
                e.code = 1;
                e.text = "cancel";
                push_ui_event(e);
                break;
            }
        }
    }

    void update_android_touch_overlay_bounds() {
#if defined(SKYROADS_PRODUCT_DEFAULT_ENHANCED)
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSizeInPixels(window_, &width, &height) ||
            width <= 0 || height <= 0) return;
        const skyroads::ProductViewportLayout viewport =
            skyroads::make_product_viewport_layout({
                width, height,
                skyroads::ProductPresentationMode::EnhancedGeometry,
                settings_->pixel_aspect,
                settings_->widescreen,
            });
        constexpr float left = 288.0f;
        constexpr float top = 4.0f;
        constexpr float size = 28.0f;
        const auto& central = viewport.central_logical;
        android_touch_.set_overlay_bounds(
            (static_cast<float>(central.x) +
             left * static_cast<float>(central.width) / 320.0f) /
                static_cast<float>(viewport.output.width),
            (static_cast<float>(central.x) +
             (left + size) * static_cast<float>(central.width) / 320.0f) /
                static_cast<float>(viewport.output.width),
            (static_cast<float>(central.y) +
             (top + size) * static_cast<float>(central.height) / 200.0f) /
                static_cast<float>(viewport.output.height));
#endif
    }

    void handle_touch_up(SDL_FingerID finger, float x, float y) {
        if (ui_capture_) {
            float px = 0, py = 0;
            to_points(x, y, px, py);
            push_gestures(gestures_.up(static_cast<int64_t>(finger), px, py, now_ms()));
            return;
        }
        apply_touch_changes(android_touch_.up(
            static_cast<int64_t>(finger), x, y,
            SDL_GetTicksNS() / UINT64_C(1000000)));
    }

    void handle_touch_cancel(SDL_FingerID finger) {
        (void)gestures_.cancel(static_cast<int64_t>(finger));
        apply_touch_changes(android_touch_.cancel(
            static_cast<int64_t>(finger)));
    }

    void apply_touch_changes(
        const std::vector<skyroads::AndroidTouchActionChange>& changes) {
        for (const auto& change : changes) {
            const std::size_t index = static_cast<std::size_t>(change.action);
            if (change.down) {
                ++touch_counts_[index];
                touch_release_deadline_ns_[index] = 0;
            } else if (touch_counts_[index] != 0) {
                if (change.action == ProductAction::Jump) {
                    touch_release_deadline_ns_[index] = SDL_GetTicksNS() +
                        UINT64_C(120000000);
                    continue;
                }
                --touch_counts_[index];
            }
            input_.set(
                ProductInputSource::Touch,
                change.action, touch_counts_[index] != 0);
        }
    }

    void release_all_touches() {
        apply_touch_changes(android_touch_.cancel_all());
        input_.release_source(ProductInputSource::Touch);
        touch_counts_.fill(0);
        touch_release_deadline_ns_.fill(0);
    }

    void release_due_touch_actions() {
        const std::uint64_t now = SDL_GetTicksNS();
        for (std::size_t index = 0;
             index < touch_release_deadline_ns_.size(); ++index) {
            if (touch_release_deadline_ns_[index] == 0 ||
                now < touch_release_deadline_ns_[index]) continue;
            touch_release_deadline_ns_[index] = 0;
            touch_counts_[index] = 0;
            input_.set(ProductInputSource::Touch,
                static_cast<ProductAction>(index), false);
        }
    }

    // Redraws what is behind a menu or the settings panel: the original
    // menu screen, or the road's last picture in the current mode.
    void draw_overlay_background(int width, int height) {
        const bool enhanced = settings_menu_ == nullptr && has_last_gameplay_ && last_mesh_ &&
            !skyroads::product_uses_faithful_indexed_compatibility({
                width, height, settings_->presentation,
                settings_->pixel_aspect, settings_->widescreen});
        if (enhanced) {
            auto packet = skyroads::make_product_presentation_packet(
                last_mesh_, *last_previous_, *last_current_,
                settings_->interpolation ? last_alpha_ : 1.0,
                {width, height, skyroads::ProductPresentationMode::EnhancedGeometry,
                 settings_->pixel_aspect, settings_->widescreen});
            packet.sample.palette = last_palette_;
            packet.sample.palette_gain = last_palette_gain_;
            renderer_.draw_enhanced(api_, packet, *last_layers_);
            return;
        }
        const skyroads::ProductViewportLayout viewport =
            skyroads::make_product_viewport_layout({
                width, height,
                skyroads::ProductPresentationMode::FaithfulIndexed,
                settings_->pixel_aspect, false});
        if (settings_menu_ != nullptr) {
            renderer_.draw_faithful_indexed(api_, settings_menu_->pixels, settings_menu_->palette, viewport);
        } else {
            renderer_.draw_faithful_indexed(api_, last_indexed_, last_palette_, viewport);
        }
    }

public:
    // Shows a menu panel until an action is chosen (its index) or Back (-1).
    // Over gameplay the live picture stays underneath; otherwise the panel
    // sits on the launcher backdrop. Settings can be opened from it via
    // `settings_action`.
    int run_menu(skyroads::MenuView& view, bool over_gameplay, int settings_action = -1) {
        skyroads::UiCanvas canvas;
        input_.clear_edges();
        const bool previous_capture = ui_capture_;
        set_ui_capture(true);
        const std::uint64_t start = SDL_GetTicksNS();
        int result = -1;
        for (;;) {
            pump_events();
            if (quitting_) break;
            if (suspended_) {
                SDL_Delay(16);
                continue;
            }
            int width = 0;
            int height = 0;
            window_pixel_size(width, height);
            const float density = window_pixel_density();
            // In proportion to the window, so it reads the same at any size.
            const int pw = std::clamp(width * 42 / 100, std::min(width, 420), width);
            const int scale = std::max(1, pw / 260);
            view.set_touch(touch_input_, int(touch_target_points() * density));
            const int ph = std::min(height, view.preferred_height(scale, pw));
            const int px = (width - pw) / 2;
            const int py_top = (height - ph) / 2;
            using K = skyroads::LauncherInput::Kind;
            bool done = false;
            auto feed = [&](const skyroads::LauncherInput& in) {
                const skyroads::MenuResult r = view.handle(in);
                if (r.back) {
                    result = -1;
                    done = true;
                } else if (r.chosen >= 0 && r.chosen == settings_action) {
                    run_settings_panel();
                    input_.clear_edges();
                    set_ui_capture(true);
                } else if (r.chosen >= 0) {
                    result = r.chosen;
                    done = true;
                }
            };
            for (const auto& e : take_ui_events()) {
                // Over gameplay the menu has its own panel-sized canvas; on
                // the backdrop it is drawn into a full-window canvas, so its
                // rows are already in window pixels.
                const float x = e.x * density - (over_gameplay ? float(px) : 0.0f);
                const float y = e.y * density - (over_gameplay ? float(py_top) : 0.0f);
                if (e.kind == UiEvent::Kind::Click) feed({K::Click, x, y});
                else if (e.kind == UiEvent::Kind::Motion) feed({K::Motion, x, y});
            }
            const std::pair<ProductAction, K> semantic[] = {
                {ProductAction::Up, K::Up}, {ProductAction::Down, K::Down},
                {ProductAction::Left, K::Left}, {ProductAction::Right, K::Right},
                {ProductAction::Confirm, K::Confirm}, {ProductAction::Jump, K::Confirm},
                {ProductAction::Back, K::Back}};
            for (const auto& [action, kind] : semantic) {
                if (!done && input_.consume_pressed(action)) feed({kind});
            }
            if (done) break;
            make_current();
            const double t = (SDL_GetTicksNS() - start) / 1e9;
            if (over_gameplay) {
                draw_overlay_background(width, height);
                if (canvas.width() != pw || canvas.height() != ph) canvas.resize(pw, ph);
                canvas.clear(skyroads::rgb(0x000000));
                view.draw(canvas, {0, 0, pw, ph}, t);
                renderer_.draw_rgba_canvas_region(
                    api_, canvas.pixels().data(), pw, ph, px, height - py_top - ph);
            } else {
                if (canvas.width() != width || canvas.height() != height) canvas.resize(width, height);
                canvas.vertical_gradient({0, 0, width, height}, skyroads::rgb(0x05061a), skyroads::rgb(0x1a0b2e));
                view.draw(canvas, {px, py_top, pw, ph}, t);
                renderer_.draw_rgba_canvas(api_, canvas.pixels().data(), width, height, width, height);
            }
            finish_present();
            SDL_Delay(8);
        }
        set_ui_capture(previous_capture);
        input_.clear_edges();
        resync_frame_clock();
        return result;
    }

    // After time spent outside the gameplay loop (a menu), restart frame
    // pacing from now instead of trying to catch up.
    void resync_frame_clock() {
        next_tick_ns_ = SDL_GetTicksNS();
        tick_remainder_ = 0;
        next_render_ns_ = next_tick_ns_;
    }

private:
    void run_settings_panel() {
        skyroads::SettingsView view;
        view.set_title("SETTINGS");
        view.set_footer("Arrows or click to change   Esc Resume");
        view.set_items(skyroads::make_setting_items(*settings_, display_refresh_hz_));
        skyroads::UiCanvas canvas;
        input_.clear_edges();
        const bool previous_capture = ui_capture_;
        set_ui_capture(true);
        const std::uint64_t start = SDL_GetTicksNS();
        for (;;) {
            pump_events();
            if (quitting_ || suspended_) {
                if (quitting_) break;
                SDL_Delay(16);
                continue;
            }
            int width = 0;
            int height = 0;
            window_pixel_size(width, height);
            const float density = window_pixel_density();
            // In proportion to the window, so it reads the same at any size.
            const int pw = std::clamp(width * 62 / 100, std::min(width, 520), width);
            const int ph = std::clamp(height * 64 / 100, std::min(height, 400), height);
            const int px = (width - pw) / 2;
            const int py_top = (height - ph) / 2;
            using K = skyroads::LauncherInput::Kind;
            bool close = false;
            auto feed = [&](const skyroads::LauncherInput& in) {
                const skyroads::SettingsResult r = view.handle(in);
                if (r.changed >= 0) {
                    apply_setting(view.items()[std::size_t(r.changed)]);
                    view.set_items(skyroads::make_setting_items(*settings_, display_refresh_hz_));
                }
                close = close || r.close;
            };
            for (const auto& e : take_ui_events()) {
                const float x = e.x * density - float(px);
                const float y = e.y * density - float(py_top);
                if (e.kind == UiEvent::Kind::Click) {
                    feed({e.code == SDL_BUTTON_RIGHT ? K::Editor : K::Click, x, y});
                } else if (e.kind == UiEvent::Kind::Motion) {
                    // Left button held (not a finger): a volume bar follows.
                    feed({e.code == 1 && !e.touch ? K::Drag : K::Motion, x, y});
                } else if (e.kind == UiEvent::Kind::Release && e.code == SDL_BUTTON_LEFT) {
                    feed({K::Release, x, y});
                } else if (e.kind == UiEvent::Kind::Wheel) {
                    feed({K::Wheel, 0, e.y});
                } else if (e.kind == UiEvent::Kind::Scroll) {
                    feed({K::Scroll, e.x * density, e.y * density});
                }
            }
            view.set_touch(touch_input_, int(touch_target_points() * density));
            const std::pair<ProductAction, K> semantic[] = {
                {ProductAction::Up, K::Up}, {ProductAction::Down, K::Down},
                {ProductAction::Left, K::Left}, {ProductAction::Right, K::Right},
                {ProductAction::Confirm, K::Confirm}, {ProductAction::Jump, K::Confirm},
                {ProductAction::Back, K::Back}, {ProductAction::Overlay, K::Back}};
            for (const auto& [action, kind] : semantic) {
                if (input_.consume_pressed(action)) feed({kind});
            }
            if (close) break;
            make_current();
            draw_overlay_background(width, height);
            if (canvas.width() != pw || canvas.height() != ph) canvas.resize(pw, ph);
            canvas.clear(skyroads::rgb(0x000000));
            view.draw(canvas, {0, 0, pw, ph}, (SDL_GetTicksNS() - start) / 1e9, true);
            renderer_.draw_rgba_canvas_region(
                api_, canvas.pixels().data(), pw, ph, px, height - py_top - ph);
            finish_present();
            SDL_Delay(8);
        }
        set_ui_capture(previous_capture);
        input_.clear_edges();
    }

    bool smoke_ = false;
    bool window_locked_ = false;  // hidden, smoke or fixed size: never fullscreen
    std::string capture_frame_;
public:
    struct FileChoice {
        std::string tag;
        std::string path;
    };

private:
    struct FileChoices {
        std::mutex mutex;
        std::vector<FileChoice> ready;
    };
    std::shared_ptr<FileChoices> file_choices_ = std::make_shared<FileChoices>();

    void show_file_dialog(std::string tag, const char* kind, const char* extension, const std::string& name,
                          bool save) {
        struct Request {
            std::shared_ptr<FileChoices> sink;
            std::string tag;
            std::string kind;
            std::string pattern;
            std::string location;
            SDL_DialogFileFilter filter{};
        };
        auto* r = new Request{file_choices_, std::move(tag), kind, extension, {}, {}};
        r->filter = {r->kind.c_str(), r->pattern.c_str()};
        if (save) {
            const char* documents = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
            r->location = (documents ? std::string(documents) : std::string()) + name;
        }
        const SDL_DialogFileCallback done = [](void* user, const char* const* files, int) {
            std::unique_ptr<Request> request(static_cast<Request*>(user));
            FileChoice choice{request->tag, files && files[0] ? std::string(files[0]) : std::string()};
            std::lock_guard<std::mutex> lock(request->sink->mutex);
            request->sink->ready.push_back(std::move(choice));
        };
        if (save) {
            SDL_ShowSaveFileDialog(done, r, window_, &r->filter, 1, r->location.c_str());
        } else {
            SDL_ShowOpenFileDialog(done, r, window_, &r->filter, 1, nullptr, false);
        }
    }

    const skyroads::UiCanvas* panel_ = nullptr;
    int panel_x_ = 0;
    int panel_y_ = 0;
public:
    void set_capture_after(std::uint64_t presents) { capture_skip_ = presents; }
    // A fixed size (captures) keeps the window windowed.
    void set_window_size(int width, int height) {
        if (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) SDL_SetWindowFullscreen(window_, false);
        window_locked_ = true;
        SDL_SetWindowSize(window_, width, height);
    }

    // Native open/save dialogs. They answer later (SDL calls back, possibly
    // from another thread); take_file_choice() hands the answers to the
    // main loop. An empty path means the dialog was cancelled.
    void ask_open_file(std::string tag, const char* kind, const char* extension) {
        show_file_dialog(std::move(tag), kind, extension, {}, false);
    }
    void ask_save_file(std::string tag, const char* kind, const char* extension, const std::string& name) {
        show_file_dialog(std::move(tag), kind, extension, name, true);
    }
    std::optional<FileChoice> take_file_choice() {
        std::lock_guard<std::mutex> lock(file_choices_->mutex);
        if (file_choices_->ready.empty()) return std::nullopt;
        FileChoice c = std::move(file_choices_->ready.front());
        file_choices_->ready.erase(file_choices_->ready.begin());
        return c;
    }
    // A UI panel composited over every present until cleared; window
    // pixels, top-left origin.
    void set_present_panel(const skyroads::UiCanvas* canvas, int x, int y) {
        panel_ = canvas;
        panel_x_ = x;
        panel_y_ = y;
    }
    bool capture_written() const { return capture_written_; }
private:
    std::uint64_t capture_skip_ = 0;
    bool capture_written_ = false;
    bool quitting_ = false;
    bool suspended_ = false;
    bool gameplay_active_ = false;
    bool enhanced_gameplay_diagnostic_reported_ = false;
    bool watch_installed_ = false;
    SDL_Window* window_ = nullptr;
    SDL_GLContext context_ = nullptr;
    skyroads::SdlGles3Api api_;
    skyroads::Gles3Renderer renderer_;
    skyroads::ProductSemanticInput input_;
    skyroads::Settings* settings_ = nullptr;
    std::function<void()> settings_changed_;
    std::function<void(bool)> suspension_changed_;
    skyroads::AndroidTouchControls android_touch_;
    std::vector<OpenGamepad> gamepads_;
    std::array<
        std::size_t,
        static_cast<std::size_t>(ProductAction::Count)>
        touch_counts_{};
    std::array<
        std::uint64_t,
        static_cast<std::size_t>(ProductAction::Count)>
        touch_release_deadline_ns_{};
    std::uint64_t next_tick_ns_ = 0;
    std::uint64_t tick_remainder_ = 0;
    std::uint64_t next_render_ns_ = 0;
    double display_refresh_hz_ = 60.0;
    std::uint64_t performance_window_start_ns_ = 0;
    std::uint64_t performance_window_frames_ = 0;
    std::uint64_t performance_window_ticks_ = 0;
    double measured_fps_ = 0.0;
    double measured_tps_ = 0.0;
    skyroads::UiCanvas frame_rate_;
    // The pacer wakes this long before a deadline (and waits out the rest).
    static constexpr std::uint64_t kSpinNs = UINT64_C(200000);
    // Presents so far, and the last indexed picture presented (to skip an
    // unchanged one).
    std::uint64_t present_serial_ = 0;
    std::uint64_t indexed_serial_ = ~std::uint64_t(0);
    int indexed_w_ = 0, indexed_h_ = 0;
    std::uint64_t indexed_at_ = 0;
    skyroads::IndexedFrame indexed_pixels_{};
    skyroads::GameplayPalette indexed_palette_{};
    // SKYROADS_FRAME_STATS.
    std::uint64_t stats_last_ = 0, stats_start_ = 0;
    std::vector<std::uint64_t> stats_intervals_;
    std::atomic<bool> terminate_requested_{false};
    std::atomic<bool> background_requested_{false};
    std::atomic<bool> foreground_requested_{false};
};

} // namespace shell
