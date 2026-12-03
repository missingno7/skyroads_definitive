#include "overlay_menus.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "library_view.hpp"
#include "menu_view.hpp"
#include "product_input.hpp"
#include "product_platform.hpp"
#include "settings.hpp"
// (After SDL: the list leaves out the window item on Android, which it
// learns from SDL's platform macro.)
#include "settings_menu.hpp"
#include "settings_view.hpp"
#include "ui_canvas.hpp"

namespace shell {

namespace {

using skyroads::ProductAction;

// The settings list in a panel until it is closed, over `menu` (an original
// menu screen) or the road's last picture.
void run_settings_panel(ProductPlatform& platform, skyroads::Settings& settings,
                        const skyroads::ProductUiSurface* menu) {
    skyroads::SettingsView view;
    view.set_title("SETTINGS");
    view.set_footer("Arrows or click to change   Esc Resume");
    view.set_items(skyroads::make_setting_items(settings, platform.display_refresh_hz()));
    skyroads::UiCanvas canvas;
    platform.input().clear_edges();
    const bool previous_capture = platform.ui_capture();
    platform.set_ui_capture(true);
    const std::uint64_t start = SDL_GetTicksNS();
    for (;;) {
        platform.pump_events();
        if (platform.quitting() || platform.suspended()) {
            if (platform.quitting()) break;
            SDL_Delay(16);
            continue;
        }
        int width = 0;
        int height = 0;
        platform.window_pixel_size(width, height);
        const float density = platform.window_pixel_density();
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
                skyroads::apply_setting_item(view.items()[std::size_t(r.changed)], settings);
                platform.settings_changed();
                view.set_items(skyroads::make_setting_items(settings, platform.display_refresh_hz()));
            }
            close = close || r.close;
        };
        for (const auto& e : platform.take_ui_events()) {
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
        view.set_touch(platform.touch_input(), int(platform.touch_target_points() * density));
        const std::pair<ProductAction, K> semantic[] = {
            {ProductAction::Up, K::Up}, {ProductAction::Down, K::Down},
            {ProductAction::Left, K::Left}, {ProductAction::Right, K::Right},
            {ProductAction::Confirm, K::Confirm}, {ProductAction::Jump, K::Confirm},
            {ProductAction::Back, K::Back}, {ProductAction::Overlay, K::Back}};
        for (const auto& [action, kind] : semantic) {
            if (platform.input().consume_pressed(action)) feed({kind});
        }
        if (close) break;
        if (canvas.width() != pw || canvas.height() != ph) canvas.resize(pw, ph);
        canvas.clear(skyroads::rgb(0x000000));
        view.draw(canvas, {0, 0, pw, ph}, (SDL_GetTicksNS() - start) / 1e9, true);
        platform.present_overlay(canvas, px, py_top, menu);
        SDL_Delay(8);
    }
    platform.set_ui_capture(previous_capture);
    platform.input().clear_edges();
}

} // namespace

int run_menu(ProductPlatform& platform, skyroads::Settings& settings, skyroads::MenuView& view,
             bool over_gameplay, int settings_action) {
    skyroads::UiCanvas canvas;
    platform.input().clear_edges();
    const bool previous_capture = platform.ui_capture();
    platform.set_ui_capture(true);
    const std::uint64_t start = SDL_GetTicksNS();
    int result = -1;
    for (;;) {
        platform.pump_events();
        if (platform.quitting()) break;
        if (platform.suspended()) {
            SDL_Delay(16);
            continue;
        }
        int width = 0;
        int height = 0;
        platform.window_pixel_size(width, height);
        const float density = platform.window_pixel_density();
        // In proportion to the window, so it reads the same at any size.
        const int pw = std::clamp(width * 42 / 100, std::min(width, 420), width);
        const int scale = std::max(1, pw / 260);
        view.set_touch(platform.touch_input(), int(platform.touch_target_points() * density));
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
                run_settings_panel(platform, settings, nullptr);
                platform.input().clear_edges();
                platform.set_ui_capture(true);
            } else if (r.chosen >= 0) {
                result = r.chosen;
                done = true;
            }
        };
        for (const auto& e : platform.take_ui_events()) {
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
            if (!done && platform.input().consume_pressed(action)) feed({kind});
        }
        if (done) break;
        const double t = (SDL_GetTicksNS() - start) / 1e9;
        if (over_gameplay) {
            if (canvas.width() != pw || canvas.height() != ph) canvas.resize(pw, ph);
            canvas.clear(skyroads::rgb(0x000000));
            view.draw(canvas, {0, 0, pw, ph}, t);
            platform.present_overlay(canvas, px, py_top);
        } else {
            if (canvas.width() != width || canvas.height() != height) canvas.resize(width, height);
            canvas.vertical_gradient({0, 0, width, height}, skyroads::rgb(0x05061a), skyroads::rgb(0x1a0b2e));
            view.draw(canvas, {px, py_top, pw, ph}, t);
            platform.present_canvas(canvas.pixels(), width, height);
        }
        SDL_Delay(8);
    }
    platform.set_ui_capture(previous_capture);
    platform.input().clear_edges();
    platform.resync_frame_clock();
    return result;
}

void open_settings(ProductPlatform& platform, skyroads::Settings& settings,
                   const skyroads::ProductUiSurface* menu) {
    if (menu == nullptr && !platform.has_gameplay_picture()) return;
    run_settings_panel(platform, settings, menu);
    platform.resync_frame_clock();
}

} // namespace shell
