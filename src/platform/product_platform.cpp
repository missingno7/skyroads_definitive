#include "product_platform.hpp"

#include <GLES3/gl3.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "product_flow.hpp"
#include "product_presentation.hpp"
#include "sdl_runtime.hpp"
#include "settings.hpp"

// The window, the settings that concern it, the app's lifecycle, the GL
// context, frame pacing and the native file dialogs. Presenting is in
// product_platform_present.cpp, input in product_platform_input.cpp.

namespace shell {

namespace {

// The pacer wakes this long before a deadline (and waits out the rest).
constexpr std::uint64_t kSpinNs = UINT64_C(200000);

} // namespace

struct ProductPlatform::FileChoices {
    std::mutex mutex;
    std::vector<FileChoice> ready;
};

ProductPlatform::ProductPlatform(
    std::string capture_frame,
    skyroads::Settings& settings,
    std::function<void()> on_settings_changed)
    : capture_frame_(std::move(capture_frame)),
      file_choices_(std::make_shared<FileChoices>()),
      settings_(&settings),
      on_settings_changed_(std::move(on_settings_changed)) {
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
        SDL_WINDOW_RESIZABLE;
    window_ = SDL_CreateWindow("SkyRoads Definitive", 1280, 800, flags);
    if (window_ == nullptr) {
        fail_sdl("SDL_CreateWindow");
    }
    // Fullscreen is borderless at the desktop resolution (no mode
    // change).
    SDL_SetWindowFullscreenMode(window_, nullptr);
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

ProductPlatform::~ProductPlatform() {
    if (watch_installed_) {
        SDL_RemoveEventWatch(
            &ProductPlatform::lifecycle_watch, this);
    }
    for (const OpenGamepad& gamepad : gamepads_) {
        SDL_CloseGamepad(gamepad.handle);
    }
    gamepads_.clear();
    destroy_context();
    if (window_ != nullptr) {
        SDL_DestroyWindow(window_);
    }
}

void ProductPlatform::set_session_listener(
    std::function<void()> settings_changed,
    std::function<void(bool suspended)> suspension_changed) {
    session_settings_changed_ = std::move(settings_changed);
    session_suspension_changed_ = std::move(suspension_changed);
}

void ProductPlatform::clear_session_listener() {
    session_settings_changed_ = nullptr;
    session_suspension_changed_ = nullptr;
}

void ProductPlatform::set_window_title(const std::string& title) {
    SDL_SetWindowTitle(window_, title.c_str());
}

void ProductPlatform::set_window_size(int width, int height) {
    if (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) SDL_SetWindowFullscreen(window_, false);
    window_locked_ = true;
    SDL_SetWindowSize(window_, width, height);
}

void ProductPlatform::window_pixel_size(int& width, int& height) const {
    if (!SDL_GetWindowSizeInPixels(window_, &width, &height)) {
        fail_sdl("SDL_GetWindowSizeInPixels");
    }
}

float ProductPlatform::window_pixel_density() const {
    const float d = SDL_GetWindowPixelDensity(window_);
    return d > 0.0f ? d : 1.0f;
}

bool ProductPlatform::enhanced_presentation() const {
    return settings_->presentation ==
        skyroads::ProductPresentationMode::EnhancedGeometry;
}

void ProductPlatform::settings_changed() {
    apply_settings();
    next_render_ns_ = SDL_GetTicksNS();
    notify_settings_changed();
}

void ProductPlatform::apply_settings() {
    renderer_.set_crt_strength(skyroads::crt_strength(settings_->crt));
    renderer_.set_wide_background(settings_->wide_background);
    apply_fullscreen();
}

// Saved first (the constructor's callback), then heard by the session.
void ProductPlatform::notify_settings_changed() {
    if (on_settings_changed_) on_settings_changed_();
    if (session_settings_changed_) session_settings_changed_();
}

void ProductPlatform::toggle_fullscreen() {
    if (window_locked_) return;
    settings_->fullscreen = !settings_->fullscreen;
    apply_fullscreen();
    notify_settings_changed();
}

void ProductPlatform::apply_fullscreen() {
#if !defined(SDL_PLATFORM_ANDROID)
    if (window_locked_ || window_ == nullptr) return;
    const bool now = (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
    if (now != settings_->fullscreen) SDL_SetWindowFullscreen(window_, settings_->fullscreen);
#endif
}

double ProductPlatform::detect_display_refresh_hz() const {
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

bool SDLCALL ProductPlatform::lifecycle_watch(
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

void ProductPlatform::apply_lifecycle_requests() {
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

void ProductPlatform::enter_background() {
    if (suspended_) return;
    release_all_touches();
    suspended_ = true;
    if (session_suspension_changed_) session_suspension_changed_(true);
}

void ProductPlatform::enter_foreground() {
    if (!suspended_) return;
    recreate_context();
    // Discard elapsed wall time while the app was suspended.  The next
    // simulation deadline starts now; no burst of catch-up ticks can
    // occur after an Android foreground transition.
    next_tick_ns_ = SDL_GetTicksNS();
    next_render_ns_ = next_tick_ns_;
    tick_remainder_ = 0;
    suspended_ = false;
    if (session_suspension_changed_) session_suspension_changed_(false);
}

void ProductPlatform::create_context(bool lost) {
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

void ProductPlatform::destroy_context() {
    if (context_ == nullptr) return;
    if (SDL_GL_MakeCurrent(window_, context_)) {
        glFinish();
        if (renderer_.ready()) {
            renderer_.destroy_context_resources(api_);
            // ANGLE may defer object deletion.  Complete that work while
            // the EGL surface/context are unquestionably live.
            glFinish();
        }
    } else {
        // A genuinely lost platform context cannot accept deletion
        // commands.  The renderer's tested loss seam discards names.
        renderer_.abandon_lost_context();
        SDL_ClearError();
    }
    (void)SDL_GL_MakeCurrent(window_, nullptr);
    SDL_GL_DestroyContext(context_);
    context_ = nullptr;
}

void ProductPlatform::recreate_context() {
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

void ProductPlatform::make_current() {
    if (context_ == nullptr ||
        !SDL_GL_MakeCurrent(window_, context_)) {
        fail_sdl("SDL_GL_MakeCurrent");
    }
}

void ProductPlatform::set_gameplay_active(bool active) {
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

void ProductPlatform::wait_until_next_outer_frame(
    const std::function<void(double)>& present) {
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

void ProductPlatform::resync_frame_clock() {
    next_tick_ns_ = SDL_GetTicksNS();
    tick_remainder_ = 0;
    next_render_ns_ = next_tick_ns_;
}

void ProductPlatform::reset_performance_metrics() {
    performance_window_start_ns_ = SDL_GetTicksNS();
    performance_window_frames_ = 0;
    performance_window_ticks_ = 0;
    measured_fps_ = 0.0;
    measured_tps_ = 0.0;
}

void ProductPlatform::update_performance_metrics(std::uint64_t now) {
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

void ProductPlatform::note_performance_frame() {
    ++performance_window_frames_;
    update_performance_metrics(SDL_GetTicksNS());
}

void ProductPlatform::note_gameplay_tick() {
    ++performance_window_ticks_;
    update_performance_metrics(SDL_GetTicksNS());
}

void ProductPlatform::show_file_dialog(std::string tag, const char* kind, const char* extension,
                                       const std::string& name, bool save) {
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

void ProductPlatform::ask_open_file(std::string tag, const char* kind, const char* extension) {
    show_file_dialog(std::move(tag), kind, extension, {}, false);
}

void ProductPlatform::ask_save_file(std::string tag, const char* kind, const char* extension,
                                    const std::string& name) {
    show_file_dialog(std::move(tag), kind, extension, name, true);
}

std::optional<ProductPlatform::FileChoice> ProductPlatform::take_file_choice() {
    std::lock_guard<std::mutex> lock(file_choices_->mutex);
    if (file_choices_->ready.empty()) return std::nullopt;
    FileChoice c = std::move(file_choices_->ready.front());
    file_choices_->ready.erase(file_choices_->ready.begin());
    return c;
}

} // namespace shell
