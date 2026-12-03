#include "platform.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "presentation.hpp"
#include "settings.hpp"

// Platform: the event pump, and what keys, gamepads and fingers
// mean. Screens that capture UI events get them as UiEvent; everything
// else arrives as semantic actions in SemanticInput.

namespace shell {

using skyroads::AppAction;
using skyroads::InputSource;

namespace {

std::optional<AppAction> keyboard_action(
    SDL_Scancode code) {
    switch (code) {
    case SDL_SCANCODE_UP:
    case SDL_SCANCODE_W:
        return AppAction::Up;
    case SDL_SCANCODE_DOWN:
    case SDL_SCANCODE_S:
        return AppAction::Down;
    case SDL_SCANCODE_LEFT:
    case SDL_SCANCODE_A:
        return AppAction::Left;
    case SDL_SCANCODE_RIGHT:
    case SDL_SCANCODE_D:
        return AppAction::Right;
    case SDL_SCANCODE_SPACE:
        return AppAction::Jump;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
        return AppAction::Confirm;
    case SDL_SCANCODE_ESCAPE:
        return AppAction::Back;
    case SDL_SCANCODE_F1:
    case SDL_SCANCODE_TAB:
    case SDL_SCANCODE_P:
        return AppAction::Overlay;
    default:
        return std::nullopt;
    }
}

// The keys that are a game control on a road and a page's own key elsewhere.
bool page_key(SDL_Scancode code) {
    switch (code) {
    case SDL_SCANCODE_W:
    case SDL_SCANCODE_A:
    case SDL_SCANCODE_S:
    case SDL_SCANCODE_D:
    case SDL_SCANCODE_TAB:
    case SDL_SCANCODE_P:
        return true;
    default:
        return false;
    }
}

bool is_fullscreen_key(const SDL_KeyboardEvent& key) {
#if defined(SDL_PLATFORM_ANDROID)
    (void)key;
    return false;
#else
    if (key.scancode == SDL_SCANCODE_F11) return true;
    return (key.scancode == SDL_SCANCODE_RETURN || key.scancode == SDL_SCANCODE_KP_ENTER) &&
           (key.mod & SDL_KMOD_ALT) != 0;
#endif
}

std::uint64_t now_ms() { return SDL_GetTicksNS() / UINT64_C(1000000); }

} // namespace

void Platform::script_keys(const std::string& names) {
    std::size_t start = 0;
    while (start <= names.size() && !names.empty()) {
        const std::size_t end = std::min(names.find(',', start), names.size());
        const std::string name = names.substr(start, end - start);
        if (name == "-") {
            scripted_keys_.push_back(0);
        } else {
            const SDL_Scancode code = SDL_GetScancodeFromName(name.c_str());
            if (code == SDL_SCANCODE_UNKNOWN) throw std::invalid_argument("--keys: unknown key " + name);
            scripted_keys_.push_back(int(code));
        }
        start = end + 1;
    }
}

void Platform::pump_events() {
    // A scripted key every 30 pumps: time for a page to open in between.
    if (scripted_next_ < scripted_keys_.size() && ++scripted_pumps_ % 30 == 0) {
        const int code = scripted_keys_[scripted_next_++];
        for (const bool down : {true, false}) {
            if (code == 0) break;
            SDL_Event key{};
            key.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            key.key.scancode = SDL_Scancode(code);
            key.key.key = SDL_GetKeyFromScancode(SDL_Scancode(code), SDL_KMOD_NONE, false);
            key.key.down = down;
            SDL_PushEvent(&key);
        }
    }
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
                InputSource::Keyboard);
            input_.release_source(
                InputSource::Gamepad);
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
                     int(event.key.scancode), 0, 0, {}, 0});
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

std::vector<UiEvent> Platform::take_ui_events() {
    std::vector<UiEvent> out;
    out.swap(ui_events_);
    return out;
}

void Platform::set_ui_capture(bool capture) {
    if (capture != ui_capture_) {
        // Fingers down now belong to the other mode; start both afresh.
        release_all_touches();
        gestures_.cancel_all();
    }
    ui_capture_ = capture;
    if (!capture) ui_events_.clear();
}

void Platform::push_ui_event(UiEvent event) {
    if (ui_capture_) ui_events_.push_back(std::move(event));
}

float Platform::touch_target_points() const { return 48.0f * points_per_dp(); }

void Platform::set_touch_pointer_mode(bool on) { gestures_.set_pointer_mode(on); }

void Platform::set_text_input(bool enabled) {
    if (enabled) SDL_StartTextInput(window_);
    else SDL_StopTextInput(window_);
}

void Platform::set_text_input_area(int x, int y, int w, int h) {
    const SDL_Rect area{x, y, w, h};
    SDL_SetTextInputArea(window_, &area, 0);
}

void Platform::open_gamepad(SDL_JoystickID id) {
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

void Platform::close_gamepad(SDL_JoystickID id) {
    const auto found = std::find_if(
        gamepads_.begin(), gamepads_.end(),
        [id](const OpenGamepad& gamepad) {
            return gamepad.id == id;
        });
    if (found == gamepads_.end()) return;
    SDL_CloseGamepad(found->handle);
    gamepads_.erase(found);
    input_.release_source(InputSource::Gamepad);
}

void Platform::handle_key(
    SDL_Scancode code, bool down, bool repeat) {
    const auto action = keyboard_action(code);
    if (!action || (repeat && down)) return;
    // While a page of the interface has the keyboard (the library, a menu,
    // the editor) its letters and Tab are that page's own keys: W A S D do
    // not also move its cursor, and Tab and P do not also open the settings
    // (F1 does). A release always passes, so a key held when the page
    // opened is let go.
    if (down && ui_capture_ && page_key(code)) return;
    input_.set(
        InputSource::Keyboard,
        *action, down);
}

void Platform::handle_gamepad_button(uint8_t button, bool down) {
    if (down && gamepad_keys_) {
        SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
        switch (button) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP: key = SDL_SCANCODE_UP; break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: key = SDL_SCANCODE_DOWN; break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: key = SDL_SCANCODE_LEFT; break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: key = SDL_SCANCODE_RIGHT; break;
        case SDL_GAMEPAD_BUTTON_SOUTH: key = SDL_SCANCODE_RETURN; break;
        case SDL_GAMEPAD_BUTTON_EAST: key = SDL_SCANCODE_ESCAPE; break;
        default: break;
        }
        if (key != SDL_SCANCODE_UNKNOWN) push_ui_event({UiEvent::Kind::Key, int(key), 0, 0, {}, 0});
    }
    std::optional<AppAction> action;
    switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
        action = AppAction::Up;
        break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
        action = AppAction::Down;
        break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        action = AppAction::Left;
        break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        action = AppAction::Right;
        break;
    case SDL_GAMEPAD_BUTTON_SOUTH:
        action = gameplay_active_
            ? AppAction::Jump
            : AppAction::Confirm;
        break;
    case SDL_GAMEPAD_BUTTON_EAST:
        action = AppAction::Back;
        break;
    case SDL_GAMEPAD_BUTTON_START:
        action = AppAction::Overlay;
        break;
    case SDL_GAMEPAD_BUTTON_NORTH:
        action = AppAction::Menu;
        break;
    default:
        break;
    }
    if (action) {
        input_.set(
            InputSource::Gamepad,
            *action, down);
    }
}

void Platform::handle_gamepad_axis(uint8_t axis, Sint16 value) {
    constexpr Sint16 threshold = 12000;
    if (axis == SDL_GAMEPAD_AXIS_LEFTX) {
        input_.set(
            InputSource::Gamepad,
            AppAction::Left,
            value < -threshold);
        input_.set(
            InputSource::Gamepad,
            AppAction::Right,
            value > threshold);
    } else if (axis == SDL_GAMEPAD_AXIS_LEFTY) {
        input_.set(
            InputSource::Gamepad,
            AppAction::Up,
            value < -threshold);
        input_.set(
            InputSource::Gamepad,
            AppAction::Down,
            value > threshold);
    }
}

// Screens that take pointer input (ui_capture) get gestures; gameplay and
// the original's own menus get AndroidTouchControls. SDL's mouse events
// made from touches are off (sdl_runtime.cpp), so a touch has one meaning.
void Platform::handle_touch_down(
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

void Platform::handle_touch_move(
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

void Platform::to_points(float nx, float ny, float& x, float& y) const {
    int w = 0, h = 0;
    SDL_GetWindowSize(window_, &w, &h);
    x = nx * float(w);
    y = ny * float(h);
}

// Window points per density-independent pixel (160 dpi), from the
// display's content scale: about 2.6 on a phone, 1 on a plain desktop.
float Platform::points_per_dp() const {
    const SDL_DisplayID display = SDL_GetDisplayForWindow(window_);
    float scale = display != 0 ? SDL_GetDisplayContentScale(display) : 1.0f;
    if (!(scale > 0.0f)) scale = 1.0f;
    float density = SDL_GetWindowPixelDensity(window_);
    if (!(density > 0.0f)) density = 1.0f;
    return scale / density;
}

void Platform::push_gestures(const std::vector<skyroads::TouchGesture>& gestures) {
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
            e.cancelled = true;
            push_ui_event(e);
            break;
        }
    }
}

void Platform::update_android_touch_overlay_bounds() {
#if defined(__ANDROID__)
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSizeInPixels(window_, &width, &height) ||
        width <= 0 || height <= 0) return;
    const skyroads::ViewportLayout viewport =
        skyroads::make_viewport_layout({
            width, height,
            skyroads::PresentationMode::EnhancedGeometry,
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

void Platform::handle_touch_up(SDL_FingerID finger, float x, float y) {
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

void Platform::handle_touch_cancel(SDL_FingerID finger) {
    (void)gestures_.cancel(static_cast<int64_t>(finger));
    apply_touch_changes(android_touch_.cancel(
        static_cast<int64_t>(finger)));
}

void Platform::apply_touch_changes(
    const std::vector<skyroads::AndroidTouchActionChange>& changes) {
    for (const auto& change : changes) {
        const std::size_t index = static_cast<std::size_t>(change.action);
        if (change.down) {
            ++touch_counts_[index];
            touch_release_deadline_ns_[index] = 0;
        } else if (touch_counts_[index] != 0) {
            if (change.action == AppAction::Jump) {
                touch_release_deadline_ns_[index] = SDL_GetTicksNS() +
                    UINT64_C(120000000);
                continue;
            }
            --touch_counts_[index];
        }
        input_.set(
            InputSource::Touch,
            change.action, touch_counts_[index] != 0);
    }
}

void Platform::release_all_touches() {
    apply_touch_changes(android_touch_.cancel_all());
    input_.release_source(InputSource::Touch);
    touch_counts_.fill(0);
    touch_release_deadline_ns_.fill(0);
}

void Platform::release_due_touch_actions() {
    const std::uint64_t now = SDL_GetTicksNS();
    for (std::size_t index = 0;
         index < touch_release_deadline_ns_.size(); ++index) {
        if (touch_release_deadline_ns_[index] == 0 ||
            now < touch_release_deadline_ns_[index]) continue;
        touch_release_deadline_ns_[index] = 0;
        touch_counts_[index] = 0;
        input_.set(InputSource::Touch,
            static_cast<AppAction>(index), false);
    }
}

} // namespace shell
