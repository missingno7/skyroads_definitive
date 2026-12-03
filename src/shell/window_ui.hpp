// Between the window and the screens drawn in software (src/app): the
// size of a full-window canvas, and the platform's pointer events and
// semantic actions as a view's input. What a screen does differently from
// the others stays in that screen's own loop.
#pragma once

#include <optional>
#include <utility>

#include "library_view.hpp"
#include "product_input.hpp"

namespace shell {

struct UiEvent;

// The canvas a full-window screen (the launcher, the editor) draws into:
// the window's pixels, halved in each direction on a window wider than 2400
// pixels (drawing in software stays affordable on a 4K display), and never
// smaller than the screen's layout needs.
struct WindowCanvas {
    int width = 0;
    int height = 0;
    float scale = 1.0f;  // window pixels per canvas pixel
};
WindowCanvas window_canvas(int window_width, int window_height, int min_width, int min_height);

// Where a view's pixels are in the window: a position in window points is
// at `scale` view pixels a point, less the view's corner (in its pixels).
struct ViewPlace {
    float scale = 1.0f;
    float left = 0.0f;
    float top = 0.0f;

    float x(const UiEvent& event) const;
    float y(const UiEvent& event) const;
};

// A pointer event as a view's input, at the view's pixels:
//   a click    Click; DoubleClick for the second of a pair, Context for
//              the right button; `touch` as the event says
//   motion     Drag while the left mouse button is held (not a finger),
//              else Motion
//   a release  Release, for the left button (none for the others)
//   the wheel  Wheel (y: notches)
//   a finger dragging the content  Scroll (how far it moves, view pixels)
// Nothing for the other events (keys, text, a dropped file, a pinch).
std::optional<skyroads::LauncherInput> pointer_input(const UiEvent& event, const ViewPlace& place);

// The semantic actions that mean the same on every screen, in the order
// the screens read them. Back, Jump, Menu and Overlay follow in each
// screen's own table: Jump confirms in a menu and marks in the library.
inline constexpr std::pair<skyroads::ProductAction, skyroads::LauncherInput::Kind> kCommonActions[] = {
    {skyroads::ProductAction::Up, skyroads::LauncherInput::Kind::Up},
    {skyroads::ProductAction::Down, skyroads::LauncherInput::Kind::Down},
    {skyroads::ProductAction::Left, skyroads::LauncherInput::Kind::Left},
    {skyroads::ProductAction::Right, skyroads::LauncherInput::Kind::Right},
    {skyroads::ProductAction::Confirm, skyroads::LauncherInput::Kind::Confirm},
};

} // namespace shell
