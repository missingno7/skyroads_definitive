// The original game's own screens as indexed pictures: the intro, the main
// menu, the settings and help screens and the road select, composed from
// one game's decoded menu pictures the way the original composes them.
// Functions of those pictures and of the flow's cursors and progress only.
#pragma once

#include <cstddef>
#include <optional>

#include "menu_surface.hpp"

namespace skyroads {
class MenuFlow;
struct IntroAnimation;
}

namespace shell {

struct MenuAssets;

// The intro's background with the animation's palette, before its first
// frame; and a title card (`stream_index` 1.. of INTRO.LZS) over it.
skyroads::MenuSurface make_intro_animation_surface(
    const MenuAssets& assets,
    const skyroads::IntroAnimation& animation);
skyroads::MenuSurface make_intro_card_surface(
    const MenuAssets& assets,
    std::size_t stream_index);

// The main menu fading in over the finished animation (`time` 0..50), with
// the cursor on an item (0..2) when one is given; the menu as it stands;
// and its fade to black (`time` 0..36).
skyroads::MenuSurface make_main_menu_fade_surface(
    const MenuAssets& assets,
    const skyroads::IntroAnimation& animation,
    std::size_t time,
    std::optional<std::size_t> cursor = std::nullopt);
skyroads::MenuSurface make_main_menu_surface(
    const MenuAssets& assets,
    const skyroads::IntroAnimation& animation,
    std::size_t cursor);
skyroads::MenuSurface make_main_menu_exit_surface(
    const MenuAssets& assets,
    const skyroads::IntroAnimation& animation,
    std::size_t cursor,
    std::size_t time);

// The settings screen (the flow's cursor and the stored choices) and a
// help page.
skyroads::MenuSurface make_settings_surface(
    const MenuAssets& assets,
    const skyroads::MenuFlow& flow);
skyroads::MenuSurface make_help_surface(
    const MenuAssets& assets,
    std::size_t page);

// The road select with the flow's completion markers and selected road;
// fading in from black and out to it (`time` 0..36).
skyroads::MenuSurface make_level_surface(
    const MenuAssets& assets,
    const skyroads::MenuFlow& flow,
    bool draw_cursor = true);
skyroads::MenuSurface make_level_fade_surface(
    const MenuAssets& assets,
    const skyroads::MenuFlow& flow,
    std::size_t time,
    bool draw_cursor = false);
skyroads::MenuSurface make_level_exit_surface(
    const MenuAssets& assets,
    const skyroads::MenuFlow& flow,
    std::size_t time);

} // namespace shell
