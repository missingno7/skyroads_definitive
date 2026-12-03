#include "gameplay_adapters.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <stdexcept>
#include <string>

#include "audio_output.hpp"
#include "demo_controller.hpp"
#include "faithful_frame.hpp"
#include "gameplay_core.hpp"
#include "ghost.hpp"
#include "gles3_renderer.hpp"
#include "product_audio_mixer.hpp"
#include "product_flow.hpp"
#include "product_input.hpp"
#include "product_platform.hpp"
#include "product_ui.hpp"
#include "settings.hpp"

namespace shell {

namespace {

using skyroads::ProductAction;

} // namespace

// ------------------------------------------------------------------- input

SdlGameplayInput::SdlGameplayInput(
    ProductPlatform& platform,
    const skyroads::DemoController& demo,
    GameplayBridgeState& bridge)
    : platform_(&platform),
      demo_(&demo),
      bridge_(&bridge) {}

skyroads::InputActions SdlGameplayInput::read_actions(
    std::uint64_t simulation_tick,
    const skyroads::GameplayState& live) {
    (void)simulation_tick;
    platform_->pump_events();
    if (demo_mode_) {
        // Index DEMO.REC by the live position at this tick.
        return demo_->sample(live.position.x);
    }
    return platform_->input().gameplay_actions();
}

skyroads::InputActions SdlGameplayInput::read_actions(
    std::uint64_t simulation_tick) {
    (void)simulation_tick;
    platform_->pump_events();
    if (demo_mode_) {
        return demo_->sample(
            bridge_->has_state
            ? bridge_->state.position.x
            : skyroads::kGameplayStart);
    }
    return platform_->input().gameplay_actions();
}

bool SdlGameplayInput::escape_requested(
    std::uint64_t displayed_frames) {
    (void)displayed_frames;
    platform_->pump_events();
    if (platform_->quitting()) return true;
    if (demo_mode_) {
        return
            platform_->input().consume_pressed(
                ProductAction::Back) ||
            platform_->input().consume_pressed(
                ProductAction::Confirm) ||
            platform_->input().consume_pressed(
                ProductAction::Jump);
    }
    return platform_->input().held(ProductAction::Back);
}

bool SdlGameplayInput::pause_requested() {
    // The central overlay is modal inside the presentation adapter.
    // Returning true here would enter the target's key-poll busy loop.
    return false;
}

bool SdlGameplayInput::any_key_pressed() {
    return
        platform_->input().held(ProductAction::Up) ||
        platform_->input().held(ProductAction::Down) ||
        platform_->input().held(ProductAction::Left) ||
        platform_->input().held(ProductAction::Right) ||
        platform_->input().held(ProductAction::Jump) ||
        platform_->input().held(ProductAction::Confirm) ||
        platform_->input().held(ProductAction::Back);
}

// ------------------------------------------------------------------- sound

SdlGameplayAudio::SdlGameplayAudio(
    const skyroads::SfxArchive& archive,
    SdlAudioOutput& output,
    const skyroads::Settings& settings,
    bool sampled_sfx)
    : gameplay_(archive),
      output_(&output),
      settings_(&settings),
      sampled_sfx_(sampled_sfx) {
    gameplay_.set_backend(
        skyroads::GameplayAudioBackend::SoundBlaster);
}

bool SdlGameplayAudio::sound_busy(const skyroads::GameplayState& state,
                                  const skyroads::GameplaySfxTape& tick) const {
    // Busy/not-busy is gameplay authority: the state's clock and
    // sound_started_at, and for the PC speaker the effects emitted so
    // far (GameplaySoundGate). Host mixer cursor state must never change
    // a bounce or SFX decision.
    return gate_.busy(state, tick);
}

void SdlGameplayAudio::begin_level() {
    const bool speaker = speaker_now();
    gate_ = skyroads::GameplaySoundGate(
        speaker ? skyroads::GameplaySoundDevice::PcSpeaker
                : skyroads::GameplaySoundDevice::SoundBlaster,
        settings_->muted);
    gameplay_.set_backend(speaker ? skyroads::GameplayAudioBackend::PcSpeaker
                                  : skyroads::GameplayAudioBackend::SoundBlaster);
    gameplay_.begin_level();
    output_->begin_sfx_timeline();
}

skyroads::GameplaySoundGate SdlGameplayAudio::sound_gate() const {
    return skyroads::GameplaySoundGate(gate_.device(), gate_.silent());
}

void SdlGameplayAudio::advance_by(std::uint32_t logical_ticks) {
    output_->advance_sfx_timeline(logical_ticks);
}

void SdlGameplayAudio::emit_sfx(
    const skyroads::GameplaySfxEmission& emission) {
    gate_.emitted(emission.event, emission.clock);
    gameplay_.set_silence(settings_->muted);
    // The device you hear follows the setting at once (changed on a
    // road, the next effect already plays on it). The gate above keeps
    // the device the road began with: it decides when a bounce sound
    // may start, which the run records, so that changes at the next
    // road or attempt.
    gameplay_.set_backend(speaker_now() ? skyroads::GameplayAudioBackend::PcSpeaker
                                        : skyroads::GameplayAudioBackend::SoundBlaster);
    const skyroads::GameplayAudioCommandTape tape =
        gameplay_.dispatch(emission.event, emission.clock);
    skyroads::ProductSfxPlaybackOptions options;
    if (settings_->stereo) {
        options.spatial_mode =
            skyroads::ProductSfxSpatialMode::EqualPowerStereo;
        const std::int32_t centered =
            static_cast<std::int32_t>(emission.position.y) -
            0x8000;
        options.semantic_pan = std::clamp<std::int32_t>(
            centered, -skyroads::kProductSfxSemanticPanLimit,
            skyroads::kProductSfxSemanticPanLimit);
    }
    const skyroads::ProductAudioSubmitResult result =
        output_->submit_sfx(tape, options);
    if (result !=
        skyroads::ProductAudioSubmitResult::Accepted) {
        throw std::runtime_error(
            "SDL product audio rejected gameplay command tape: " +
            std::to_string(static_cast<unsigned>(result)));
    }
}

bool SdlGameplayAudio::speaker_now() const {
    return !sampled_sfx_ || settings_->sound_device == skyroads::GameplaySoundDevice::PcSpeaker;
}

// ----------------------------------------------------------------- picture

SdlGameplayVideo::SdlGameplayVideo(
    ProductPlatform& platform,
    GameplayBridgeState& bridge)
    : platform_(&platform),
      bridge_(&bridge) {}

void SdlGameplayVideo::begin_level(
    std::size_t playable_level,
    std::size_t /*archive_index*/,
    std::size_t world,
    const skyroads::DecodedRoadLevel& level,
    const skyroads::TrekArchive& trek,
    const skyroads::GameplayVisualAssets& visuals,
    const skyroads::IndexedFrame& bootstrap,
    const skyroads::GameplayPalette& palette) {
    world_ = world;
    visuals_ = &visuals;
    frame_ = bootstrap;
    palette_ = palette;
    game_palette_ = palette;
    picture_.begin_level(playable_level, world, level, trek, visuals, palette);
    // Road-end page pacing belongs only to the completed level.  Leaving
    // this set makes every normal page flip in the next level render an
    // extra frame and wait at the 36 Hz road-end cadence.
    road_end_active_ = false;
    platform_->set_gameplay_active(true);
}

void SdlGameplayVideo::begin_game_scratch() {}

void SdlGameplayVideo::reset_dashboard(
    const skyroads::GameplayDashboardReset& reset) {
    (void)reset;
}

void SdlGameplayVideo::reset_page() {}

void SdlGameplayVideo::restore_background(
    const skyroads::GameplayBackgroundRestore& restore) {
    (void)restore;
    if (visuals_ != nullptr) {
        frame_ = visuals_->base_frame(world_);
    }
}

void SdlGameplayVideo::draw_gravity_indicator(
    const skyroads::GameplayGravityIndicator& indicator) {
    (void)indicator;
}

uint16_t SdlGameplayVideo::select_jump_pose(
    int16_t vertical_velocity,
    uint16_t height) {
    return skyroads::GameplayPicture::jump_pose(vertical_velocity, height);
}

uint16_t SdlGameplayVideo::select_turn_pose(
    uint16_t cross_road_coordinate) {
    return skyroads::GameplayPicture::turn_pose(cross_road_coordinate);
}

void SdlGameplayVideo::draw_opening_ship(
    const skyroads::GameplayOpeningShip& opening) {
    const skyroads::FaithfulFrameResult result = picture_.render_opening(opening);
    update_enhanced_presentation(
        skyroads::initial_gameplay_state(picture_.config()), result, false);
    if (!platform_->enhanced_presentation()) {
        platform_->present_indexed(frame_, palette_);
    }
}

void SdlGameplayVideo::palette_transition(
    skyroads::GameplayPaletteTransition transition,
    uint16_t ticks) {
    skyroads::ProductUiSurface screen{
        frame_, palette_,
    };
    if (platform_->enhanced_presentation() && picture_.has_scenes()) {
        const std::size_t steps =
            std::max<std::size_t>(1u, ticks);
        std::uint64_t next_step_ns = SDL_GetTicksNS();
        for (std::size_t step = 0;
             step <= steps && !platform_->quitting();
             ++step) {
            const int percentage = static_cast<int>(
                step * 100u / steps);
            skyroads::GameplayPalette faded = game_palette_;
            const int gain =
                transition ==
                    skyroads::GameplayPaletteTransition::FadeIn
                ? percentage
                : 100 - percentage;
            for (auto& color : faded) {
                color.red = static_cast<uint8_t>(
                    static_cast<int>(color.red) *
                    gain / 100);
                color.green = static_cast<uint8_t>(
                    static_cast<int>(color.green) *
                    gain / 100);
                color.blue = static_cast<uint8_t>(
                    static_cast<int>(color.blue) *
                    gain / 100);
            }
            platform_->present_gameplay(
                frame_, faded, picture_.mesh(),
                picture_.previous_scene(), picture_.current_scene(),
                picture_.layers(), 1.0, static_cast<float>(gain) / 100.0f);
            platform_->pump_events();
            if (step != steps) {
                next_step_ns +=
                    UINT64_C(1000000000) /
                    skyroads::kProductLogicalTicksPerSecond;
                while (!platform_->quitting() &&
                       SDL_GetTicksNS() < next_step_ns) {
                    SDL_Delay(1);
                    platform_->pump_events();
                }
            }
        }
        return;
    }
    platform_->fade_indexed(
        screen,
        transition ==
            skyroads::GameplayPaletteTransition::FadeIn,
        ticks);
}

void SdlGameplayVideo::draw_gameplay_frame(
    const skyroads::GameplayState& state,
    bool sticky) {
    const bool ghost = ghost_ != nullptr && !ghost_->done();
    picture_.set_ghost(ghost ? &ghost_->state() : nullptr, ghost && ghost_->sticky());
    bridge_->state = state;
    bridge_->has_state = true;
    const skyroads::FaithfulFrameResult result =
        picture_.render_state(state, sticky);
    update_enhanced_presentation(state, result, sticky);
}

void SdlGameplayVideo::draw_gameplay_controls(
    const skyroads::GameplayState& state) {
    (void)state;
    platform_->wait_until_next_outer_frame(
        [&](double alpha) {
            present(alpha);
        });
}

void SdlGameplayVideo::begin_road_end() {
    road_end_active_ = true;
}

void SdlGameplayVideo::switch_pages(uint16_t visible_page) {
    visible_page_ = visible_page;
    if (!road_end_active_) return;
    // run_gameplay_road_end shows a page a tick, as driving does: the
    // same pacer (the display's rate, smooth between ticks) instead of
    // one still frame and a tick's sleep, which dropped the road end
    // to 36 frames a second.
    platform_->wait_until_next_outer_frame(
        [&](double alpha) {
            present(alpha);
        });
}

void SdlGameplayVideo::initialize_completion_screen() {
    // ega_init() changes no framebuffer pixels in the original VGA path.
    // Keep the final gameplay page intact beneath the message.
}

void SdlGameplayVideo::draw_completion_message(
    const skyroads::GameplayCompletionDisplay& display,
    const char* text) {
    (void)display;
    (void)text;
    // The recorded VGA target leaves the final road-end page unchanged.
    // Its parent text call does not produce an observable A000 page
    // change in this executable/path.
    // Completion is still the final gameplay page.  Route it through the
    // same presentation selector as road-end frames so enhanced mode
    // keeps its geometry, HUD, ship, and palette transition alive until
    // the product flow actually takes ownership of the next menu.
    present(1.0);
}

void SdlGameplayVideo::delay_ticks(uint16_t ticks) {
    const std::uint64_t deadline =
        SDL_GetTicksNS() +
        UINT64_C(1000000000) * ticks /
            skyroads::kProductLogicalTicksPerSecond;
    while (!platform_->quitting() &&
           SDL_GetTicksNS() < deadline) {
        platform_->pump_events();
        present(1.0);
        SDL_Delay(8);
    }
}

void SdlGameplayVideo::end_level() {
    platform_->set_gameplay_active(false);
}

void SdlGameplayVideo::update_enhanced_presentation(
    const skyroads::GameplayState& state,
    const skyroads::FaithfulFrameResult& result,
    bool sticky) {
    frame_ = result.pixels;
    palette_ = result.palette;
    picture_.update_enhanced(state, result, sticky, visible_page_);
    if (menu_button_) add_android_menu_button(picture_.layers());
}

void SdlGameplayVideo::add_android_menu_button(skyroads::ProductEnhancedRasterLayers& layers) {
    (void)layers;
#if defined(__ANDROID__)
    // A discoverable Android-only replacement for the former invisible
    // top-screen F1 zone.  It is a 40 logical-pixel (>48 dp on the
    // supported landscape layouts) top-right button drawn above the HUD.
    constexpr std::size_t left = 288;
    constexpr std::size_t top = 4;
    constexpr std::size_t size = 28;
    for (std::size_t y = top; y < top + size; ++y) {
        for (std::size_t x = left; x < left + size; ++x) {
            const bool border = x == left || y == top ||
                x + 1 == left + size || y + 1 == top + size;
            const bool menu_line =
                x >= left + 6 && x < left + size - 6 &&
                ((y >= top + 7 && y < top + 10) ||
                 (y >= top + 13 && y < top + 16) ||
                 (y >= top + 19 && y < top + 22));
            const std::size_t at = y * skyroads::kFaithfulWidth + x;
            layers.foreground[at] = border ? 67 : menu_line ? 61 : 64;
            layers.overlay_mask[at] = 1;
        }
    }
    layers.overlay_visible = true;
#endif
}

bool SdlGameplayVideo::present(double alpha) {
    if (picture_.has_scenes()) {
        return platform_->present_gameplay(
            frame_, palette_, picture_.mesh(),
            picture_.previous_scene(), picture_.current_scene(),
            picture_.layers(), alpha);
    }
    platform_->present_indexed(frame_, palette_);
    return false;
}

} // namespace shell
