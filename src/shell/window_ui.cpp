#include "window_ui.hpp"

#include <SDL3/SDL.h>

#include <algorithm>

#include "product_platform.hpp"

namespace shell {

WindowCanvas window_canvas(int window_width, int window_height, int min_width, int min_height) {
    WindowCanvas canvas;
    canvas.scale = window_width > 2400 ? 2.0f : 1.0f;
    canvas.width = std::max(min_width, int(window_width / canvas.scale));
    canvas.height = std::max(min_height, int(window_height / canvas.scale));
    return canvas;
}

float ViewPlace::x(const UiEvent& event) const { return event.x * scale - left; }
float ViewPlace::y(const UiEvent& event) const { return event.y * scale - top; }

std::optional<skyroads::LauncherInput> pointer_input(const UiEvent& event, const ViewPlace& place) {
    using K = skyroads::LauncherInput::Kind;
    switch (event.kind) {
    case UiEvent::Kind::Click: {
        skyroads::LauncherInput in{event.code == SDL_BUTTON_RIGHT ? K::Context
                                   : event.clicks >= 2 ? K::DoubleClick : K::Click,
                                   place.x(event), place.y(event)};
        in.touch = event.touch;
        return in;
    }
    case UiEvent::Kind::Motion:
        return skyroads::LauncherInput{event.code == 1 && !event.touch ? K::Drag : K::Motion,
                                       place.x(event), place.y(event)};
    case UiEvent::Kind::Release:
        if (event.code != SDL_BUTTON_LEFT) return std::nullopt;
        return skyroads::LauncherInput{K::Release, place.x(event), place.y(event)};
    case UiEvent::Kind::Wheel:
        return skyroads::LauncherInput{K::Wheel, 0, event.y};
    case UiEvent::Kind::Scroll: {
        skyroads::LauncherInput in{K::Scroll, event.x * place.scale, event.y * place.scale};
        in.touch = true;
        return in;
    }
    default:
        return std::nullopt;
    }
}

} // namespace shell
