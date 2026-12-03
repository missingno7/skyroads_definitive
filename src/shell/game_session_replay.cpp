// The replay player.
#include "game_session.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>

#include "gameplay_core.hpp"
#include "gameplay_picture.hpp"
#include "gameplay_visual_assets.hpp"
#include "overlay_menus.hpp"
#include "product_input.hpp"
#include "product_platform.hpp"
#include "replay.hpp"
#include "replay_bar.hpp"
#include "replay_playback.hpp"
#include "road_stats.hpp"
#include "roads_archive.hpp"
#include "settings.hpp"
#include "ui_canvas.hpp"
#include "window_ui.hpp"

namespace shell {

namespace {

using skyroads::ProductAction;

} // namespace

std::string run_outcome(const skyroads::RunRecord& run) {
    const std::uint32_t steps = static_cast<std::uint32_t>(run.ticks.size());
    if (run.completed()) return skyroads::RoadStats::format_ticks(run.finish_ticks);
    if (run.exit == skyroads::RunExit::Crashed) return "Crashed " + skyroads::RoadStats::format_ticks(steps);
    return "Stopped " + skyroads::RoadStats::format_ticks(steps);
}

void GameSession::watch_replay(const skyroads::RunRecord& run, const RoadSource& source) {
    const std::size_t playable = source.scene_tag;
    const std::size_t archive = source.pack() ? 0u : skyroads::road_archive_index_for_playable(playable);
    const std::size_t world = source.world;
    const skyroads::ProductResources& resources = content_.gameplay();
    const skyroads::DecodedRoadLevel level = level_of(source);
    const skyroads::RunCheck check = skyroads::check_run(run, level);
    if (!check.ok) {
        SDL_Log("replay not shown: %s (tick %u)", check.problem.c_str(), unsigned(check.tick));
        return;
    }
    skyroads::ReplayPlayback playback(run, level);
    if (request_.replay_at >= 0.0) {
        // Open paused at that moment (inspecting a frame).
        playback.set_paused(true);
        playback.seek(request_.replay_at * skyroads::kGameTicksPerSecond);
    }
    const skyroads::GameplayVisualAssets& art = source.visuals ? *source.visuals : resources.visuals();
    auto begin = [&]() {
        video_.begin_level(playable, archive, world, level, resources.trek(), art,
                           art.base_frame(world), art.palette(level.palette, world));
    };

    std::string title = source.title;
    const std::string outcome = run_outcome(run);

    skyroads::ReplayBar bar;
    skyroads::UiCanvas canvas;
    platform_.input().clear_edges();
    platform_.set_ui_capture(true);
    // A finger works like a held mouse button here, so it can drag along
    // the seek bar.
    platform_.set_touch_pointer_mode(true);
    video_.set_menu_button(false);
    bool seeking = false;  // a press that began on the seek bar is held
    (void)platform_.take_ui_events();
    std::uint64_t last = SDL_GetTicksNS();
    std::uint64_t last_input = last;
    bool done = false;
    gameplay_audio_.begin_level();
    double audio_seconds = 0.0;
    while (!done && !platform_.quitting()) {
        platform_.pump_events();
        int width = 0;
        int height = 0;
        platform_.window_pixel_size(width, height);
        const float density = platform_.window_pixel_density();
        const int margin = std::max(8, height / 60);
        // In proportion to the window; never narrower than its rows.
        const int bar_scale = skyroads::ReplayBar::scale_for(height);
        bar.set_touch(platform_.touch_input(), int(platform_.touch_target_points() * density));
        const int bw = std::min(width - 2 * margin, std::max(width * 7 / 10, bar.min_width(bar_scale)));
        const int bh = bar.height_for(bar_scale);
        const int bx = (width - bw) / 2;
        const int by = height - bh - margin;
        const ViewPlace place{density, float(bx), float(by)};
        const double tick_seconds = 1.0 / skyroads::kGameTicksPerSecond;
        using Hit = skyroads::ReplayBarHit::Kind;
        auto act = [&](Hit kind, double fraction) {
            switch (kind) {
            case Hit::PlayPause: playback.toggle_pause(); break;
            case Hit::Seek: playback.seek(fraction * playback.length()); break;
            case Hit::Slower: playback.slower(); break;
            case Hit::Faster: playback.faster(); break;
            case Hit::Close: done = true; break;
            case Hit::StepBack: playback.step(-1); break;
            case Hit::StepForward: playback.step(1); break;
            case Hit::None: break;
            }
        };
        for (const auto& e : platform_.take_ui_events()) {
            last_input = SDL_GetTicksNS();
            const float x = place.x(e), y = place.y(e);
            if (e.kind == UiEvent::Kind::Click && e.code == SDL_BUTTON_LEFT) {
                const skyroads::ReplayBarHit hit = bar.hit(x, y);
                seeking = hit.kind == Hit::Seek;
                act(hit.kind, hit.fraction);
            } else if (e.kind == UiEvent::Kind::Motion && e.code == SDL_BUTTON_LEFT && seeking) {
                // Dragging along the bar scrubs through the run.
                act(Hit::Seek, bar.seek_fraction(x));
            } else if (e.kind == UiEvent::Kind::Release) {
                seeking = false;
            }
        }
        auto pressed = [&](ProductAction a) {
            if (!platform_.input().consume_pressed(a)) return false;
            last_input = SDL_GetTicksNS();
            return true;
        };
        if (pressed(ProductAction::Back)) done = true;
        // Both are consumed, so a held pair toggles once.
        const bool confirm = pressed(ProductAction::Confirm);
        const bool jump = pressed(ProductAction::Jump);
        if (confirm || jump) playback.toggle_pause();
        const double seek_ticks = 5.0 * skyroads::kGameTicksPerSecond;
        if (pressed(ProductAction::Left)) {
            if (playback.paused()) playback.step(-1);
            else playback.seek(playback.position() - seek_ticks);
        }
        if (pressed(ProductAction::Right)) {
            if (playback.paused()) playback.step(1);
            else playback.seek(playback.position() + seek_ticks);
        }
        if (pressed(ProductAction::Up)) playback.faster();
        if (pressed(ProductAction::Down)) playback.slower();
        if (pressed(ProductAction::Overlay)) {
            open_settings(platform_, settings_);
            platform_.set_ui_capture(true);
            last = SDL_GetTicksNS();
        }
        if (done) break;

        const std::uint64_t now = SDL_GetTicksNS();
        const double elapsed = double(now - last) / 1e9;
        playback.advance(elapsed);
        last = now;
        playback.sync([&](const skyroads::GameplayState& state, bool sticky, bool fresh,
                          skyroads::ReplayFrame frame) {
            skyroads::show_view_state(video_, begin, state, sticky, fresh, frame);
        });
        // Sound effects of the ticks just played, as in a run. The sound
        // timeline runs in real time (a stall does not queue a burst);
        // a seek plays none.
        audio_seconds = std::min(audio_seconds + elapsed, 0.25);
        const auto audio_ticks = std::uint32_t(audio_seconds * skyroads::kGameTicksPerSecond);
        if (audio_ticks > 0) {
            audio_seconds -= double(audio_ticks) / skyroads::kGameTicksPerSecond;
            gameplay_audio_.advance_by(audio_ticks);
        }
        for (const skyroads::GameplaySfxEmission& e : playback.take_sfx()) gameplay_audio_.emit_sfx(e);

        // The bar hides while playing untouched.
        const bool show_bar = playback.paused() || now - last_input < UINT64_C(3000000000);
        if (show_bar) {
            if (canvas.width() != bw || canvas.height() != bh) canvas.resize(bw, bh);
            skyroads::ReplayBarState st;
            st.title = title;
            st.seconds = playback.position() * tick_seconds;
            st.length = playback.length() * tick_seconds;
            st.paused = playback.paused();
            st.ended = playback.at_end();
            char speed[16];
            std::snprintf(speed, sizeof speed, "%gx", playback.speed());
            st.speed = speed;
            st.outcome = outcome;
            bar.draw(canvas, {0, 0, bw, bh}, st, bar_scale);
            platform_.set_present_panel(&canvas, bx, by);
        }
        video_.present_frame(playback.alpha());
        platform_.set_present_panel(nullptr, 0, 0);

        // Pace as driving does (presentation may not wait for vsync): the
        // frame rate limit, the display's rate by default. Paused or at
        // the end and untouched, nothing moves: 30 frames a second.
        const bool still = (playback.paused() || playback.at_end()) && now - last_input > UINT64_C(500000000);
        const double limit = skyroads::frame_limit_hz(platform_.settings().frame_limit,
                                                      platform_.display_refresh_hz());
        const double hz = still ? 30.0 : limit <= 0.0 ? 1000.0 : std::max(30.0, limit);
        const std::uint64_t frame_ns = std::uint64_t(1e9 / hz);
        const std::uint64_t spent = SDL_GetTicksNS() - now;
        if (spent < frame_ns) SDL_DelayNS(frame_ns - spent);
    }
    platform_.set_touch_pointer_mode(false);
    video_.set_menu_button(true);
    platform_.set_ui_capture(false);
    platform_.input().clear_edges();
    video_.end_level();
    platform_.resync_frame_clock();
}

} // namespace shell
