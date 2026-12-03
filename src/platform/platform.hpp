// The window, GL context, input, presentation and native dialogs.
#pragma once

#include <SDL3/SDL.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "android_touch_controls.hpp"
#include "gameplay_visual_assets.hpp"
#include "gles3_renderer.hpp"
#include "semantic_input.hpp"
#include "sdl_gles3_api.hpp"
#include "touch_gestures.hpp"
#include "ui_canvas.hpp"

namespace skyroads {
struct MenuSurface;
struct Settings;
}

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
    std::string text;  // text input or dropped path
    int clicks = 1;    // mouse button events: 2 = double click
    float amount = 0;  // Zoom factor
    bool touch = false;  // made by a finger (screens may show touch labels)
    // Release: the press is undone, not completed (a second finger landed,
    // so it began a two-finger gesture).
    bool cancelled = false;
};

class Platform {
public:
    // `settings` is the player's one settings record; `on_settings_changed`
    // runs after every change to it (it is saved there).
    Platform(
        std::string capture_frame,
        skyroads::Settings& settings,
        std::function<void()> on_settings_changed);
    ~Platform();

    Platform(const Platform&) = delete;
    Platform& operator=(const Platform&) = delete;

    // ---- the running game session

    // The game session that is running hears what the platform learns: the
    // settings record changed (after `on_settings_changed`), and the app was
    // suspended or resumed (an Android background/foreground transition).
    // One session at a time; it clears the listener when it ends, so the
    // window and GL context survive switching between library entries.
    void set_session_listener(
        std::function<void()> settings_changed,
        std::function<void(bool suspended)> suspension_changed);
    void clear_session_listener();

    // ---- window

    void set_window_title(const std::string& title);
    // A fixed size (captures) keeps the window windowed.
    void set_window_size(int width, int height);
    void window_pixel_size(int& width, int& height) const;
    float window_pixel_density() const;
    double display_refresh_hz() const { return display_refresh_hz_; }

    // ---- settings

    const skyroads::Settings& settings() const { return *settings_; }
    bool enhanced_presentation() const;
    // The settings record was changed (an item of the settings list, the
    // original settings screen's sound switch): applies it to the window and
    // the renderer, restarts the render pacing, and tells the listeners (it
    // is saved there).
    void settings_changed();

    // ---- events and input

    // Reads the system's events: UI events (while captured), the semantic
    // input state, gamepads, touches, fullscreen keys, quit and suspension.
    void pump_events();

    // --capture-frame: once the frame is saved the run is over, wherever it
    // is (a game session, the launcher, the editor, the replay player).
    bool quitting() const { return quitting_ || (!capture_frame_.empty() && capture_written_); }
    // The app is in the background (Android): nothing is presented.
    bool suspended() const { return suspended_; }

    skyroads::SemanticInput& input() {
        return input_;
    }

    // A road is being driven or watched: the gamepad's south button jumps,
    // touches drive, the frame-rate overlay may show, and the last picture
    // is retained (present_overlay).
    void set_gameplay_active(bool active);

    // Generic UI event queue for the library browser and editor. Gameplay
    // input continues to flow through the semantic input state.
    std::vector<UiEvent> take_ui_events();
    void set_ui_capture(bool capture);
    bool ui_capture() const { return ui_capture_; }

    // The latest pointer input came from a finger.
    bool touch_input() const { return touch_input_; }
    // The usual smallest comfortable touch target, 48 dp, in window points.
    float touch_target_points() const;
    // A drawing canvas (the road editor): one finger is a held left button,
    // two fingers scroll and zoom. Otherwise a drag scrolls.
    void set_touch_pointer_mode(bool on);
    // A page driven by keys alone (the road editor): the gamepad's d-pad, A
    // and B also arrive as the arrow keys, Enter and Esc.
    void set_gamepad_keys(bool on) { gamepad_keys_ = on; }

    void set_text_input(bool enabled);
    // Where the text being typed is (window points): an on-screen keyboard
    // keeps it in view.
    void set_text_input_area(int x, int y, int w, int h);

    // ---- presenting

    // `version`: UiCanvas::version (0 = unknown, uploaded every time).
    void present_canvas(const std::vector<uint8_t>& rgba,
                        int width, int height, std::uint64_t version = 0);

    // Editor: full-window canvas plus a live enhanced 3D view confined to
    // `px,py,pw,ph` (window pixels, GL origin bottom-left).
    void present_canvas_with_preview(
        const std::vector<uint8_t>& rgba, int width, int height,
        int px, int py, int pw, int ph,
        const std::shared_ptr<const skyroads::SceneMesh>& mesh,
        const skyroads::GameplayScene& previous,
        const skyroads::GameplayScene& current,
        double alpha,
        const skyroads::EnhancedRasterLayers& layers,
        const skyroads::UiCanvas* overlay = nullptr, std::uint64_t canvas_version = 0);

    void present_indexed(
        const skyroads::IndexedFrame& pixels,
        const skyroads::GameplayPalette& palette);

    void fade_indexed(
        const skyroads::MenuSurface& surface,
        bool fade_in,
        std::uint16_t logical_ticks = 18);

    // Returns whether the enhanced renderer drew the frame (false: the
    // indexed picture was presented, or nothing while suspended). The
    // scenes and layers are referred to until gameplay ends (they are
    // redrawn under an overlay).
    bool present_gameplay(
        const skyroads::IndexedFrame& pixels,
        const skyroads::GameplayPalette& palette,
        const std::shared_ptr<const skyroads::SceneMesh>& mesh,
        const skyroads::GameplayScene& previous,
        const skyroads::GameplayScene& current,
        const skyroads::EnhancedRasterLayers& raster_layers,
        double alpha, float palette_gain = 1.0f);

    // A road's picture has been presented since gameplay became active.
    bool has_gameplay_picture() const { return has_last_gameplay_; }

    // One frame of a panel that sits over something else (a menu, the
    // settings list): `panel` at (x, y), window pixels from the top left,
    // over the road's last picture in the current display mode, or over
    // `menu`, an original menu screen.
    void present_overlay(const skyroads::UiCanvas& panel, int x, int y,
                         const skyroads::MenuSurface* menu = nullptr);

    // A UI panel composited over every present until cleared; window
    // pixels, top-left origin.
    void set_present_panel(const skyroads::UiCanvas* canvas, int x, int y);

    // ---- frame pacing

    // Waits out one 36 Hz game tick, pumping events. `present(alpha)` is
    // called once at the end in the faithful mode, and as often as the frame
    // rate limit allows meanwhile in the enhanced mode.
    void wait_until_next_outer_frame(
        const std::function<void(double)>& present);

    // After time spent outside the gameplay loop (a menu), restart frame
    // pacing from now instead of trying to catch up.
    void resync_frame_clock();

    // ---- native file dialogs

    // The answer to one ask_open_file / ask_save_file call.
    struct FileChoice {
        int request = 0;   // the number that call returned
        std::string path;  // UTF-8; empty: the dialog was cancelled
    };

    // Native open/save dialogs. They answer later (SDL calls back, possibly
    // from another thread); take_file_choice() hands the answers to the
    // main loop. Each call returns the number its answer will carry, so
    // that the asker can keep what the file is for.
    int ask_open_file(const char* kind, const char* extension);
    int ask_save_file(const char* kind, const char* extension, const std::string& name);
    std::optional<FileChoice> take_file_choice();

    // ---- frame capture (--capture-frame)

    void set_capture_after(std::uint64_t presents) { capture_skip_ = presents; }
    // The next picture presented is also written to this .ppm.
    void capture_next_present(std::string path) { capture_once_ = std::move(path); }
    // --keys: SDL key names, pressed in turn a few frames apart once the
    // window is up ("-" waits a turn), so a capture can reach a page.
    void script_keys(const std::string& names);

private:
    struct OpenGamepad {
        SDL_JoystickID id = 0;
        SDL_Gamepad* handle = nullptr;
    };
    struct FileChoices;

    // platform.cpp: window, settings, lifecycle, GL context, pacing.
    void apply_settings();
    void notify_settings_changed();
    // Alt+Enter / F11: borderless fullscreen and back; remembered.
    void toggle_fullscreen();
    void apply_fullscreen();
    double detect_display_refresh_hz() const;
    static bool SDLCALL lifecycle_watch(void* userdata, SDL_Event* event);
    void apply_lifecycle_requests();
    void enter_background();
    void enter_foreground();
    void create_context(bool lost);
    void destroy_context();
    void recreate_context();
    void make_current();
    void reset_performance_metrics();
    void update_performance_metrics(std::uint64_t now);
    void note_performance_frame();
    void note_gameplay_tick();
    int show_file_dialog(const char* kind, const char* extension, const std::string& name, bool save);

    // platform_present.cpp
    void draw_overlay_background(int width, int height, const skyroads::MenuSurface* menu);
    void finish_present();
    void draw_frame_rate(int window_height);
    void note_frame_stats();

    // platform_input.cpp
    void push_ui_event(UiEvent event);
    void open_gamepad(SDL_JoystickID id);
    void close_gamepad(SDL_JoystickID id);
    void handle_key(SDL_Scancode code, bool down, bool repeat);
    void handle_gamepad_button(uint8_t button, bool down);
    void handle_gamepad_axis(uint8_t axis, Sint16 value);
    void handle_touch_down(SDL_FingerID finger, float x, float y);
    void handle_touch_move(SDL_FingerID finger, float x, float y);
    void handle_touch_up(SDL_FingerID finger, float x, float y);
    void handle_touch_cancel(SDL_FingerID finger);
    void to_points(float nx, float ny, float& x, float& y) const;
    float points_per_dp() const;
    void push_gestures(const std::vector<skyroads::TouchGesture>& gestures);
    void update_android_touch_overlay_bounds();
    void apply_touch_changes(
        const std::vector<skyroads::AndroidTouchActionChange>& changes);
    void release_all_touches();
    void release_due_touch_actions();

    // Last gameplay presentation: an overlay redraws it underneath its
    // panel. Pointers refer to the gameplay video adapter's members and
    // are only used while gameplay is active.
    bool has_last_gameplay_ = false;
    std::shared_ptr<const skyroads::SceneMesh> last_mesh_;
    const skyroads::GameplayScene* last_previous_ = nullptr;
    const skyroads::GameplayScene* last_current_ = nullptr;
    const skyroads::EnhancedRasterLayers* last_layers_ = nullptr;
    double last_alpha_ = 1.0;
    skyroads::IndexedFrame last_indexed_{};
    skyroads::GameplayPalette last_palette_{};
    float last_palette_gain_ = 1.0f;

    std::vector<UiEvent> ui_events_;
    bool ui_capture_ = false;
    bool gamepad_keys_ = false;
    skyroads::TouchGestures gestures_;
#if defined(SDL_PLATFORM_ANDROID)
    bool touch_input_ = true;  // the latest pointer input was a finger (a phone starts so)
#else
    bool touch_input_ = false;  // the latest pointer input was a finger
#endif

    bool window_locked_ = false;  // fixed size: never fullscreen
    std::string capture_frame_;
    std::shared_ptr<FileChoices> file_choices_;
    int file_requests_ = 0;  // dialogs asked for so far: the last one's number
    const skyroads::UiCanvas* panel_ = nullptr;
    int panel_x_ = 0;
    int panel_y_ = 0;
    std::uint64_t capture_skip_ = 0;
    bool capture_written_ = false;
    std::string capture_once_;
    std::vector<int> scripted_keys_;  // scancodes still to press; 0 waits
    std::size_t scripted_next_ = 0;
    std::uint64_t scripted_pumps_ = 0;
    void write_capture(const std::string& path);
    bool quitting_ = false;
    bool suspended_ = false;
    bool gameplay_active_ = false;
    bool enhanced_gameplay_diagnostic_reported_ = false;
    bool watch_installed_ = false;
    SDL_Window* window_ = nullptr;
    SDL_GLContext context_ = nullptr;
    skyroads::SdlGles3Api api_;
    skyroads::Gles3Renderer renderer_;
    skyroads::SemanticInput input_;
    skyroads::Settings* settings_ = nullptr;
    std::function<void()> on_settings_changed_;
    std::function<void()> session_settings_changed_;
    std::function<void(bool)> session_suspension_changed_;
    skyroads::AndroidTouchControls android_touch_;
    std::vector<OpenGamepad> gamepads_;
    std::array<
        std::size_t,
        static_cast<std::size_t>(skyroads::AppAction::Count)>
        touch_counts_{};
    std::array<
        std::uint64_t,
        static_cast<std::size_t>(skyroads::AppAction::Count)>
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
