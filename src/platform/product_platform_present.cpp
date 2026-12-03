#include "product_platform.hpp"

#include <GLES3/gl3.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "product_flow.hpp"
#include "product_presentation.hpp"
#include "product_ui.hpp"
#include "sdl_runtime.hpp"
#include "settings.hpp"

// ProductPlatform: what reaches the window. Every present ends in
// finish_present (the composited panel, the frame-rate overlay, the frame
// capture, the buffer swap).

namespace shell {

void ProductPlatform::present_canvas(const std::vector<uint8_t>& rgba,
                                     int width, int height, std::uint64_t version) {
    if (suspended_) return;
    make_current();
    int out_w = 0;
    int out_h = 0;
    window_pixel_size(out_w, out_h);
    renderer_.draw_rgba_canvas(
        api_, rgba.data(), width, height, out_w, out_h, version);
    finish_present();
}

void ProductPlatform::present_canvas_with_preview(
    const std::vector<uint8_t>& rgba, int width, int height,
    int px, int py, int pw, int ph,
    const std::shared_ptr<const skyroads::ProductSceneMesh>& mesh,
    const skyroads::GameplayScene& previous,
    const skyroads::GameplayScene& current,
    double alpha,
    const skyroads::ProductEnhancedRasterLayers& layers,
    const skyroads::UiCanvas* overlay, std::uint64_t canvas_version) {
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

void ProductPlatform::present_indexed(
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

void ProductPlatform::fade_indexed(
    const skyroads::ProductUiSurface& surface,
    bool fade_in,
    std::uint16_t logical_ticks) {
    const std::size_t steps =
        std::max<std::size_t>(1u, logical_ticks);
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
        if (step != steps) {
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

bool ProductPlatform::present_gameplay(
    const skyroads::IndexedFrame& pixels,
    const skyroads::GameplayPalette& palette,
    const std::shared_ptr<const skyroads::ProductSceneMesh>& mesh,
    const skyroads::GameplayScene& previous,
    const skyroads::GameplayScene& current,
    const skyroads::ProductEnhancedRasterLayers& raster_layers,
    double alpha, float palette_gain) {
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

void ProductPlatform::present_overlay(const skyroads::UiCanvas& panel, int x, int y,
                                      const skyroads::ProductUiSurface* menu) {
    if (suspended_) return;
    make_current();
    int width = 0;
    int height = 0;
    window_pixel_size(width, height);
    draw_overlay_background(width, height, menu);
    renderer_.draw_rgba_canvas_region(
        api_, panel.pixels().data(), panel.width(), panel.height(), x, height - y - panel.height());
    finish_present();
}

void ProductPlatform::set_present_panel(const skyroads::UiCanvas* canvas, int x, int y) {
    panel_ = canvas;
    panel_x_ = x;
    panel_y_ = y;
}

// Redraws what is behind an overlay panel: the original menu screen
// `menu`, or (null) the road's last picture in the current mode.
void ProductPlatform::draw_overlay_background(int width, int height,
                                              const skyroads::ProductUiSurface* menu) {
    const bool enhanced = menu == nullptr && has_last_gameplay_ && last_mesh_ &&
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
    if (menu != nullptr) {
        renderer_.draw_faithful_indexed(api_, menu->pixels, menu->palette, viewport);
    } else {
        renderer_.draw_faithful_indexed(api_, last_indexed_, last_palette_, viewport);
    }
}

void ProductPlatform::finish_present() {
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

// "Show frame rate": frames and game ticks per second in the top left
// corner while a road runs, in either display mode.
void ProductPlatform::draw_frame_rate(int window_height) {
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

// SKYROADS_FRAME_STATS=1: every five seconds the log gets the frame
// rate and the spread of frame intervals (for pacing work).
void ProductPlatform::note_frame_stats() {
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

} // namespace shell
