#include "original_menus.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <vector>

#include "game_content.hpp"
#include "gameplay_visual_assets.hpp"
#include "intro_animation.hpp"
#include "picture_archive.hpp"
#include "product_config.hpp"
#include "product_flow.hpp"

namespace shell {

namespace {

// intro.c loads INTRO.LZS as: background (1 palette), flash (2 palettes),
// then TITLES credit cards (2 fade palettes each). TITLES is an edition
// compile-time constant: 7 in the 1993 release, 8 in the 1994-era builds.
bool intro_geometry_valid(const ProductUiAssets& assets) {
    return assets.intro.size() >= 3 &&
        assets.intro_palettes.size() == 3u + 2u * (assets.intro.size() - 2u);
}

void install_ui_palette_band(
    skyroads::ProductUiSurface& surface,
    const std::vector<skyroads::PicturePaletteColor>& palette,
    std::size_t base) {
    if (base > surface.palette.size() ||
        palette.size() > surface.palette.size() - base) {
        throw std::out_of_range(
            "product UI raw palette band exceeds 256 entries");
    }
    for (std::size_t index = 0; index < palette.size(); ++index) {
        surface.palette[base + index] = palette[index];
    }
}

} // namespace

skyroads::ProductUiSurface make_intro_animation_surface(
    const ProductUiAssets& assets,
    const skyroads::IntroAnimation& animation) {
    if (!intro_geometry_valid(assets)) {
        throw std::runtime_error(
            "INTRO.LZS decoded stream count differs");
    }
    // Do not compose this through make_intro_background_surface(): that
    // briefly nests two 320x200 surfaces on the SDL entry thread's stack.
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.intro[0], 0, false);
    if (animation.palette.size() > surface.palette.size()) {
        throw std::runtime_error(
            "ANIM.LZS palette exceeds indexed output");
    }
    surface.palette.fill({});
    for (std::size_t index = 0;
         index < animation.palette.size(); ++index) {
        surface.palette[index] = animation.palette[index];
    }
    return surface;
}

skyroads::ProductUiSurface make_intro_card_surface(
    const ProductUiAssets& assets,
    std::size_t stream_index) {
    if (!intro_geometry_valid(assets) ||
        stream_index == 0 || stream_index >= assets.intro.size()) {
        throw std::out_of_range(
            "intro card stream is out of range");
    }
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.intro[0], 0, false);
    skyroads::product_ui_draw_archive(
        surface, assets.intro[stream_index],
        stream_index == 1 ? 50 : 160, true);
    return surface;
}

skyroads::ProductUiSurface make_main_menu_fade_surface(
    const ProductUiAssets& assets,
    const skyroads::IntroAnimation& animation,
    std::size_t time,
    std::optional<std::size_t> cursor) {
    if (!intro_geometry_valid(assets) ||
        assets.main_menu.size() != 1 ||
        assets.main_menu[0].pictures.size() != 3 ||
        time > 50 ||
        (cursor && *cursor >= 3)) {
        throw std::runtime_error(
            "main-menu source asset geometry differs");
    }
    skyroads::ProductUiSurface surface =
        make_intro_animation_surface(
            assets, animation);
    // Recreate the background left by the completed/skipped ANIM stream.
    // The final authored patch restores the original background while
    // ANIM's complete live DAC remains installed.
    for (const auto& frame : animation.frames) {
        skyroads::paint_intro_animation_frame(
            surface.pixels.data(), surface.pixels.size(), frame);
    }
    skyroads::product_ui_draw_picture(
        surface, assets.intro[1].pictures[0], 50, true);
    install_ui_palette_band(
        surface, assets.intro_palettes[2], 50);
    // SDL's Android entry thread has a materially smaller stack than the
    // desktop process. Keep this optional full-screen saved background off
    // that stack; it is only needed when restoring a cursor's transparent
    // pixels and does not affect the indexed composition itself.
    std::unique_ptr<skyroads::IndexedFrame> menu_background;
    if (cursor) {
        menu_background = std::make_unique<skyroads::IndexedFrame>(
            surface.pixels);
    }
    skyroads::product_ui_draw_picture(
        surface, assets.intro[2].pictures[0], 160, true);
    skyroads::product_ui_install_palette(
        surface, assets.main_menu[0], 190);

    const int percentage =
        static_cast<int>(time * 100u / 50u);
    const auto& from = assets.intro_palettes[3];
    const auto& to = assets.intro_palettes[4];
    if (from.size() != to.size()) {
        throw std::runtime_error(
            "main-menu fade palette pair differs");
    }
    for (std::size_t index = 0; index < from.size(); ++index) {
        auto interpolate = [percentage](
                               uint8_t first,
                               uint8_t second) {
            return static_cast<uint8_t>(
                static_cast<int>(first) +
                (static_cast<int>(second) -
                 static_cast<int>(first)) *
                    percentage / 100);
        };
        surface.palette[160u + index] = {
            interpolate(from[index].red, to[index].red),
            interpolate(from[index].green, to[index].green),
            interpolate(from[index].blue, to[index].blue),
        };
    }
    if (cursor) {
        // main_menu() does not alpha-composite a new cursor over the
        // previous VGA image.  Its init_mix(bkgrpic, VGA, 1, 0) copies the
        // private background wherever the selected PICT contains local
        // index zero.  This erases portions of fadepic that lie inside the
        // cursor rectangle; ordinary transparent drawing is only
        // accidentally equivalent for the first menu item.
        const skyroads::IndexedPicture& picture =
            assets.main_menu[0].pictures[*cursor];
        for (std::size_t row = 0; row < picture.lines; ++row) {
            const std::size_t destination =
                static_cast<std::size_t>(
                    picture.destination_offset) +
                row * skyroads::kFaithfulWidth;
            if (destination > surface.pixels.size() ||
                picture.line_length >
                    surface.pixels.size() - destination) {
                throw std::out_of_range(
                    "main-menu cursor exceeds 320x200");
            }
            const std::size_t source =
                row * picture.line_length;
            for (std::size_t column = 0;
                 column < picture.line_length; ++column) {
                const uint8_t local =
                    picture.pixels[source + column];
                surface.pixels[destination + column] =
                    local == 0u
                    ? (*menu_background)[destination + column]
                    : static_cast<uint8_t>(190u + local);
            }
        }
    }
    return surface;
}

skyroads::ProductUiSurface make_main_menu_surface(
    const ProductUiAssets& assets,
    const skyroads::IntroAnimation& animation,
    std::size_t cursor) {
    return make_main_menu_fade_surface(
        assets, animation, 50, cursor);
}

skyroads::ProductUiSurface make_main_menu_exit_surface(
    const ProductUiAssets& assets,
    const skyroads::IntroAnimation& animation,
    std::size_t cursor,
    std::size_t time) {
    if (time > 36) {
        throw std::out_of_range(
            "main-menu exit fade time exceeds FADE_TIME");
    }
    skyroads::ProductUiSurface surface =
        make_main_menu_surface(assets, animation, cursor);
    // menu_palette is initialized from ANIM's complete palette before
    // main_menu() loads its background, flash, and cursor bands.  The
    // separately allocated text-fade palettes affect the live DAC only; they
    // do not replace menu_palette[160..189], which fade(menu_palette, ...)
    // restores on exit.
    surface.palette.fill({});
    for (std::size_t index = 0;
         index < animation.palette.size(); ++index) {
        surface.palette[index] = animation.palette[index];
    }
    install_ui_palette_band(
        surface, assets.intro_palettes[0], 0);
    install_ui_palette_band(
        surface, assets.intro_palettes[2], 50);
    skyroads::product_ui_install_palette(
        surface, assets.main_menu[0], 190);
    const int percentage =
        static_cast<int>(time * 100u / 36u);
    for (auto& color : surface.palette) {
        auto fade = [percentage](uint8_t component) {
            return static_cast<uint8_t>(
                static_cast<int>(component) +
                -static_cast<int>(component) *
                    percentage / 100);
        };
        color.red = fade(color.red);
        color.green = fade(color.green);
        color.blue = fade(color.blue);
    }
    return surface;
}

skyroads::ProductUiSurface make_settings_surface(
    const ProductUiAssets& assets,
    const skyroads::ProductFlow& flow) {
    if (assets.settings.size() != 2) {
        throw std::runtime_error(
            "SETMENU.LZS decoded stream count differs");
    }
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.settings[0], 200, false);
    skyroads::product_ui_install_palette(
        surface, assets.settings[1], 250);
    const std::size_t cursor = flow.settings_cursor();
    if (assets.settings[1].pictures.size() != 10 ||
        cursor >= 5) {
        throw std::runtime_error(
            "SETMENU.LZS cursor picture geometry differs");
    }
    for (std::size_t index = 0; index < 5; ++index) {
        const bool selected =
            index == std::min<std::size_t>(
                flow.config().control_device, 2u) ||
            index == std::min<std::size_t>(
                flow.config().silence, 1u) + 3u;
        if (selected) {
            skyroads::product_ui_draw_picture(
                surface,
                assets.settings[1].pictures[index + 5u],
                250, true);
        }
    }
    skyroads::product_ui_draw_picture(
        surface, assets.settings[1].pictures[cursor],
        250, true);
    return surface;
}

skyroads::ProductUiSurface make_help_surface(
    const ProductUiAssets& assets,
    std::size_t page) {
    if (page >= assets.help.size()) {
        throw std::out_of_range(
            "help page is out of range");
    }
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.help[page], 200, false);
    return surface;
}

skyroads::ProductUiSurface make_level_surface(
    const ProductUiAssets& assets,
    const skyroads::ProductFlow& flow,
    bool draw_cursor) {
    if (assets.level_select.size() != 2) {
        throw std::runtime_error(
            "GOMENU.LZS decoded stream count differs");
    }
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.level_select[0], 0, false);
    skyroads::product_ui_install_palette(
        surface, assets.level_select[1], 240);
    if (assets.level_select[1].pictures.size() != 1) {
        throw std::runtime_error(
            "GOMENU.LZS completion marker geometry differs");
    }
    const std::size_t selected = flow.selected_level();
    for (std::size_t level = 0;
         level < skyroads::kProductLevelCount; ++level) {
        const std::size_t within = level % 15u;
        const uint32_t marker_x =
            112u + (level >= 15u ? 160u : 0u);
        const uint32_t marker_y =
            14u + static_cast<uint32_t>(within / 3u) * 39u +
            static_cast<uint32_t>(within % 3u) * 9u;
        const uint16_t completions =
            std::min<uint16_t>(
                flow.config().road_completed[level], 7u);
        for (uint16_t count = 0;
             count < completions; ++count) {
            skyroads::product_ui_draw_picture_at(
                surface,
                assets.level_select[1].pictures[0],
                marker_y * 320u + marker_x +
                    static_cast<uint32_t>(count) * 7u,
                240, false);
        }
    }

    if (draw_cursor) {
        // Original draw_road_cursor: a 48x9 hollow border positioned over
        // the selected road slot.  Palette index WORLD_COLOR+1 is index 1.
        const std::size_t within = selected % 15u;
        const int x = 62 + (selected >= 15u ? 160 : 0);
        const int y =
            12 + static_cast<int>(within / 3u) * 39 +
            static_cast<int>(within % 3u) * 9;
        skyroads::product_ui_rect(surface, x, y, 48, 1, 1);
        skyroads::product_ui_rect(surface, x, y + 8, 48, 1, 1);
        skyroads::product_ui_rect(surface, x, y + 1, 1, 7, 1);
        skyroads::product_ui_rect(surface, x + 47, y + 1, 1, 7, 1);
    }
    return surface;
}

skyroads::ProductUiSurface make_level_fade_surface(
    const ProductUiAssets& assets,
    const skyroads::ProductFlow& flow,
    std::size_t time,
    bool draw_cursor) {
    if (time > 36) {
        throw std::out_of_range(
            "level-select fade time exceeds FADE_TIME");
    }
    skyroads::ProductUiSurface surface =
        make_level_surface(assets, flow, draw_cursor);
    const int percentage =
        static_cast<int>(time * 100u / 36u);
    for (auto& color : surface.palette) {
        color.red = static_cast<uint8_t>(
            static_cast<int>(color.red) * percentage / 100);
        color.green = static_cast<uint8_t>(
            static_cast<int>(color.green) * percentage / 100);
        color.blue = static_cast<uint8_t>(
            static_cast<int>(color.blue) * percentage / 100);
    }
    return surface;
}

skyroads::ProductUiSurface make_level_exit_surface(
    const ProductUiAssets& assets,
    const skyroads::ProductFlow& flow,
    std::size_t time) {
    if (time > 36) {
        throw std::out_of_range(
            "level-select exit time exceeds FADE_TIME");
    }
    skyroads::ProductUiSurface surface =
        make_level_surface(assets, flow, true);
    const int percentage =
        static_cast<int>(time * 100u / 36u);
    for (auto& color : surface.palette) {
        auto fade = [percentage](uint8_t component) {
            return static_cast<uint8_t>(
                static_cast<int>(component) +
                -static_cast<int>(component) *
                    percentage / 100);
        };
        color.red = fade(color.red);
        color.green = fade(color.green);
        color.blue = fade(color.blue);
    }
    return surface;
}

} // namespace shell
