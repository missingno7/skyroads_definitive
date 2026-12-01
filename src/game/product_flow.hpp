// Platform-neutral SkyRoads product/menu flow.
//
// This layer models target-observed routing and keeps rendering, key codes,
// clocks, random samples, persistence, and gameplay execution behind semantic
// boundaries.  A host applies the emitted effects in order.
#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

#include "music_archive.hpp"
#include "product_config.hpp"

namespace skyroads {

inline constexpr uint32_t kProductLogicalTicksPerSecond = 36;
inline constexpr uint32_t kProductOuterFramesPerSecond = 30;
inline constexpr uint32_t kProductTimerIrqsPerSecond = 180;
inline constexpr uint32_t kProductTimerIrqsPerOuterFrame = 6;

// Timing model (docs/TIMING.md). miscasm.asm programs PIT channel 0 with
// divisor 0x19E4: 1193182 / 6628 = 180.0215 Hz. The handler advances the
// 36.0043 Hz game clock `Time` on 2 of every 10 interrupts. game.c draws a
// frame, waits until Time changes, samples the player controls once, then
// runs one fixed physics step per elapsed tick.
//
//  * Original36: the behaviour on hardware fast enough to render within one
//    tick -- exactly one tick per displayed frame, ~36 fps. Default.
//  * Forged30: the Forged/PortForge oracle cadence of six interrupts per
//    displayed frame (2,1,1,1,1 ticks), kept for compatibility with that
//    project's recorded evidence.
// Physics is identical in both; only the input sampling granularity and
// the frame grouping of ticks differ.
inline constexpr uint64_t kPitInputHz = 1193182;
inline constexpr uint64_t kPitDivisor = 6628;

enum class ProductFrameCadence : uint8_t {
    Original36 = 0,
    Forged30 = 1,
};

inline const char* to_string(ProductFrameCadence cadence) {
    return cadence == ProductFrameCadence::Forged30 ? "forged30" : "original36";
}
inline constexpr std::size_t kDemoRoadMusicCount = 9;
inline constexpr std::size_t kRoadMusicCount = kDemoRoadMusicCount;
// All target editions select song 0 for the intro.  The complete game
// main_menu() selects song 1, while the ten-track demo's gomenu() selects
// song 2.  Full sky2.c selects 2 + random(0..11); the demo selects
// 1 + random(0..8).
inline constexpr uint16_t kIntroMusicSong = 0;
inline constexpr uint16_t kFullMenuMusicSong = 1;
inline constexpr uint16_t kDemoMenuMusicSong = 2;
inline constexpr uint16_t kDemoFirstRoadMusicSong = 1;
inline constexpr uint16_t kFirstRoadMusicSong = 2;

enum class ProductFlowScreen : uint8_t {
    Intro,
    MainMenu,
    Settings,
    Help,
    LevelSelect,
    AttractGameplay,
    PlayerGameplay,
    Exit,
};

enum class ProductFlowInput : uint8_t {
    None,
    Up,
    Down,
    Left,
    Right,
    Confirm,
    Back,
    Skip,
};

enum class ProductGameResult : uint8_t {
    NoCrash = 0,
    WallCrash = 1,
    Explosion = 2,
    Hole = 3,
    FuelOut = 4,
    OxygenOut = 5,
    TunnelMissed = 6,
    Abort = 7,
};

enum class ProductFlowEffectKind : uint8_t {
    PlaySong,
    EnterIntro,
    DrawMainMenu,
    DrawSettings,
    DrawHelpPage,
    DrawLevelSelect,
    StartAttractLevel,
    StartPlayerLevel,
    RestartPlayerLevel,
    SaveConfig,
    Quit,
};

struct ProductFlowEffect {
    ProductFlowEffectKind kind =
        ProductFlowEffectKind::EnterIntro;
    uint16_t value = 0;
};

using ProductFlowEffects = std::vector<ProductFlowEffect>;

struct ProductTickInput {
    ProductFlowInput command = ProductFlowInput::None;
    // A platform adapter provides edge events.  Held gameplay controls belong
    // to the gameplay input adapter, not to this menu seam.
    bool pressed = false;
};

class ProductFixedClock {
public:
    static constexpr uint64_t kNanosecondsPerSecond =
        1000000000ull;

    // Returns whole 36 Hz ticks and retains the exact rational remainder.
    uint32_t advance_nanoseconds(uint64_t nanoseconds) {
        if (nanoseconds >
            (UINT64_MAX - remainder_) /
                kProductLogicalTicksPerSecond) {
            throw std::overflow_error(
                "product clock nanosecond accumulation overflow");
        }
        const uint64_t scaled =
            nanoseconds * kProductLogicalTicksPerSecond +
            remainder_;
        const uint64_t ticks =
            scaled / kNanosecondsPerSecond;
        remainder_ = scaled % kNanosecondsPerSecond;
        if (ticks > UINT32_MAX) {
            throw std::overflow_error(
                "product clock tick result exceeds uint32_t");
        }
        if (ticks > UINT64_MAX - logical_ticks_) {
            throw std::overflow_error(
                "product clock logical-tick total overflow");
        }
        logical_ticks_ += ticks;
        return static_cast<uint32_t>(ticks);
    }

    uint64_t logical_ticks() const { return logical_ticks_; }
    uint64_t remainder() const { return remainder_; }

private:
    uint64_t logical_ticks_ = 0;
    uint64_t remainder_ = 0;
};

// Exact timer-divider phase used by the original interrupt handler.  TimCnt
// starts at zero in the zero-initialized data segment, Time increments when
// TimCnt is 0 or 5, and the signed underflow reloads it to 9.  The target
// renders 30 outer frames/s while this produces 36 gameplay ticks/s:
// 2,1,1,1,1 ticks for each repeating group of five displayed frames.
class ProductOuterFrameCadence {
public:
    explicit ProductOuterFrameCadence(int timer_count = 0) {
        set_timer_count(timer_count);
    }

    void set_timer_count(int timer_count) {
        if (timer_count < 0 || timer_count > 9) {
            throw std::out_of_range(
                "product timer divider must be in [0, 9]");
        }
        timer_count_ = timer_count;
    }

    void set_mode(ProductFrameCadence mode) { mode_ = mode; }
    ProductFrameCadence mode() const { return mode_; }

    uint32_t advance_outer_frame() {
        uint32_t ticks = 0;
        uint32_t irqs = 0;
        auto deliver_irq = [&]() {
            if (timer_count_ == 0 || timer_count_ == 5) {
                ++ticks;
            }
            --timer_count_;
            if (timer_count_ < 0) timer_count_ = 9;
            ++irqs;
        };
        if (mode_ == ProductFrameCadence::Forged30) {
            for (uint32_t irq = 0;
                 irq < kProductTimerIrqsPerOuterFrame; ++irq) {
                deliver_irq();
            }
        } else {
            // while(Time==frame_time); -- wait for exactly one tick edge.
            while (ticks == 0) deliver_irq();
        }
        last_frame_irqs_ = irqs;
        timer_irqs_ += irqs;
        logical_ticks_ += ticks;
        ++outer_frames_;
        return ticks;
    }

    uint32_t last_frame_irqs() const { return last_frame_irqs_; }

    uint64_t outer_frames() const { return outer_frames_; }
    uint64_t timer_irqs() const { return timer_irqs_; }
    uint64_t logical_ticks() const { return logical_ticks_; }
    int timer_count() const { return timer_count_; }

private:
    ProductFrameCadence mode_ = ProductFrameCadence::Forged30;
    uint32_t last_frame_irqs_ = 0;
    int timer_count_ = 0;
    uint64_t outer_frames_ = 0;
    uint64_t timer_irqs_ = 0;
    uint64_t logical_ticks_ = 0;
};

inline uint16_t target_road_music_index(
    uint16_t random_sample, int last_index,
    std::size_t road_music_count = kDemoRoadMusicCount) {
    if (road_music_count == 0 ||
        road_music_count > UINT16_MAX) {
        throw std::out_of_range(
            "road music count is outside the target domain");
    }
    uint16_t selected = static_cast<uint16_t>(
        random_sample % road_music_count);
    if (last_index >= 0 &&
        selected == static_cast<uint16_t>(last_index)) {
        selected = static_cast<uint16_t>(
            (selected + 1u) % road_music_count);
    }
    return selected;
}

class ProductFlow {
public:
    explicit ProductFlow(
        ProductConfig config = {}, std::size_t help_pages = 3,
        std::size_t music_song_count = kDemoMusicSongCount)
        : config_(std::move(config)),
          help_pages_(help_pages) {
        if (help_pages_ == 0) {
            throw std::invalid_argument(
                "product flow requires at least one help page");
        }
        if (music_song_count != kDemoMusicSongCount &&
            music_song_count != kFullMusicSongCount) {
            throw std::invalid_argument(
                "product flow requires a supported music archive");
        }
        if (music_song_count == kFullMusicSongCount) {
            menu_music_song_ = kFullMenuMusicSong;
            first_road_music_song_ = kFirstRoadMusicSong;
            road_music_count_ =
                kFullMusicSongCount - kFirstRoadMusicSong;
        } else {
            menu_music_song_ = kDemoMenuMusicSong;
            // The demo menu's song is also part of its road bank: sky2.c
            // selects 1 + random(0..8).
            first_road_music_song_ = kDemoFirstRoadMusicSong;
            road_music_count_ = kDemoRoadMusicCount;
        }
    }

    ProductFlowEffects start() {
        require_screen(ProductFlowScreen::Intro);
        return {
            {ProductFlowEffectKind::PlaySong, kIntroMusicSong},
            {ProductFlowEffectKind::EnterIntro, 0},
        };
    }

    ProductFlowEffects restore_level_select(uint16_t selected_level) {
        require_screen(ProductFlowScreen::Intro);
        if (selected_level >= kProductLevelCount) {
            throw std::out_of_range(
                "restored product level is out of range");
        }
        selected_level_ = selected_level;
        screen_ = ProductFlowScreen::LevelSelect;
        current_song_ = menu_music_song_;
        return {
            {ProductFlowEffectKind::PlaySong, menu_music_song_},
            {ProductFlowEffectKind::DrawLevelSelect, selected_level_},
        };
    }

    ProductFlowEffects restore_main_menu(uint16_t cursor) {
        require_screen(ProductFlowScreen::Intro);
        if (cursor >= 3u) {
            throw std::out_of_range(
                "restored main-menu cursor is out of range");
        }
        main_menu_cursor_ = cursor;
        screen_ = ProductFlowScreen::MainMenu;
        current_song_ = menu_music_song_;
        return {
            {ProductFlowEffectKind::PlaySong, menu_music_song_},
            {ProductFlowEffectKind::DrawMainMenu, main_menu_cursor_},
        };
    }

    // Development bridge entry: an imported gameplay session has already
    // selected and entered this road.  The clean product can therefore
    // consume its native result through finish_game without retaining Oracle
    // flow or VM state.
    ProductFlowEffects restore_player_gameplay(uint16_t selected_level) {
        require_screen(ProductFlowScreen::Intro);
        if (selected_level >= kProductLevelCount) {
            throw std::out_of_range(
                "restored player level is out of range");
        }
        selected_level_ = selected_level;
        screen_ = ProductFlowScreen::PlayerGameplay;
        return {};
    }

    ProductFlowScreen screen() const { return screen_; }
    uint16_t main_menu_cursor() const {
        return main_menu_cursor_;
    }
    uint16_t settings_cursor() const {
        return settings_cursor_;
    }
    uint16_t selected_level() const {
        return selected_level_;
    }
    uint16_t help_page() const { return help_page_; }
    int last_road_music_index() const {
        return last_road_music_index_;
    }
    uint16_t current_song() const { return current_song_; }
    const ProductConfig& config() const { return config_; }

    ProductFlowEffects finish_intro(bool skipped) {
        require_screen(ProductFlowScreen::Intro);
        if (skipped) return enter_main_menu(false);
        screen_ = ProductFlowScreen::AttractGameplay;
        current_song_ = kIntroMusicSong;
        return {
            {ProductFlowEffectKind::StartAttractLevel, 0},
        };
    }

    ProductFlowEffects input(
        const ProductTickInput& input_event,
        uint16_t random_sample = 0) {
        if (!input_event.pressed ||
            input_event.command == ProductFlowInput::None) {
            return {};
        }
        switch (screen_) {
        case ProductFlowScreen::MainMenu:
            return input_main_menu(input_event.command);
        case ProductFlowScreen::Settings:
            return input_settings(input_event.command);
        case ProductFlowScreen::Help:
            return input_help(input_event.command);
        case ProductFlowScreen::LevelSelect:
            return input_level_select(
                input_event.command, random_sample);
        default:
            return {};
        }
    }

    ProductFlowEffects finish_game(ProductGameResult result) {
        if (screen_ == ProductFlowScreen::AttractGameplay) {
            if (result == ProductGameResult::Abort) {
                return enter_main_menu(true);
            }
            screen_ = ProductFlowScreen::Intro;
            current_song_ = kIntroMusicSong;
            return {
                {ProductFlowEffectKind::PlaySong, kIntroMusicSong},
                {ProductFlowEffectKind::EnterIntro, 0},
            };
        }
        require_screen(ProductFlowScreen::PlayerGameplay);

        if (result == ProductGameResult::NoCrash) {
            config_.record_completion(selected_level_);
            selected_level_ = static_cast<uint16_t>(
                selected_level_ + 1u);
            clamp_level();
            screen_ = ProductFlowScreen::LevelSelect;
            current_song_ = menu_music_song_;
            return {
                {ProductFlowEffectKind::SaveConfig, 0},
                {ProductFlowEffectKind::PlaySong, menu_music_song_},
                {ProductFlowEffectKind::DrawLevelSelect,
                 selected_level_},
            };
        }
        if (result == ProductGameResult::Abort) {
            screen_ = ProductFlowScreen::LevelSelect;
            current_song_ = menu_music_song_;
            return {
                {ProductFlowEffectKind::PlaySong, menu_music_song_},
                {ProductFlowEffectKind::DrawLevelSelect,
                 selected_level_},
            };
        }

        // The target's inner game loop retries the same road after a crash
        // without selecting another song or returning to the road menu.
        return {
            {ProductFlowEffectKind::RestartPlayerLevel,
             selected_level_},
        };
    }

private:
    void require_screen(ProductFlowScreen expected) const {
        if (screen_ != expected) {
            throw std::logic_error(
                "product flow operation is invalid for this screen");
        }
    }

    void clamp_level() {
        if (selected_level_ >= kProductLevelCount) {
            selected_level_ = static_cast<uint16_t>(
                kProductLevelCount - 1u);
        }
    }

    ProductFlowEffects enter_main_menu(bool draw) {
        screen_ = ProductFlowScreen::MainMenu;
        current_song_ = menu_music_song_;
        return {
            {ProductFlowEffectKind::PlaySong, menu_music_song_},
            {ProductFlowEffectKind::DrawMainMenu,
             static_cast<uint16_t>(draw ? 1u : 0u)},
        };
    }

    ProductFlowEffects input_main_menu(
        ProductFlowInput command) {
        switch (command) {
        case ProductFlowInput::Up:
            if (main_menu_cursor_ != 0) --main_menu_cursor_;
            break;
        case ProductFlowInput::Down:
            if (main_menu_cursor_ < 2) ++main_menu_cursor_;
            break;
        case ProductFlowInput::Back:
            screen_ = ProductFlowScreen::Exit;
            return {{ProductFlowEffectKind::Quit, 0}};
        case ProductFlowInput::Confirm:
            if (main_menu_cursor_ == 0) {
                screen_ = ProductFlowScreen::LevelSelect;
                return {
                    {ProductFlowEffectKind::DrawLevelSelect,
                     selected_level_},
                };
            }
            if (main_menu_cursor_ == 1) {
                screen_ = ProductFlowScreen::Settings;
                return {
                    {ProductFlowEffectKind::DrawSettings,
                     settings_cursor_},
                };
            }
            screen_ = ProductFlowScreen::Help;
            help_page_ = 0;
            return {
                {ProductFlowEffectKind::DrawHelpPage, help_page_},
            };
        default:
            break;
        }
        return {
            {ProductFlowEffectKind::DrawMainMenu,
             main_menu_cursor_},
        };
    }

    ProductFlowEffects input_settings(
        ProductFlowInput command) {
        switch (command) {
        case ProductFlowInput::Left:
            if (settings_cursor_ != 0) --settings_cursor_;
            break;
        case ProductFlowInput::Right:
            if (settings_cursor_ < 4) ++settings_cursor_;
            break;
        case ProductFlowInput::Up:
            if (settings_cursor_ == 3) settings_cursor_ = 0;
            else if (settings_cursor_ == 4) settings_cursor_ = 1;
            break;
        case ProductFlowInput::Down:
            if (settings_cursor_ == 0) settings_cursor_ = 3;
            else if (settings_cursor_ < 3) settings_cursor_ = 4;
            break;
        case ProductFlowInput::Confirm:
            if (settings_cursor_ <= 2) {
                config_.control_device = settings_cursor_;
            } else {
                config_.silence = static_cast<uint16_t>(
                    settings_cursor_ - 3u);
            }
            break;
        case ProductFlowInput::Back:
            screen_ = ProductFlowScreen::MainMenu;
            return {
                {ProductFlowEffectKind::SaveConfig, 0},
                {ProductFlowEffectKind::DrawMainMenu,
                 main_menu_cursor_},
            };
        default:
            break;
        }
        return {
            {ProductFlowEffectKind::DrawSettings,
             settings_cursor_},
        };
    }

    ProductFlowEffects input_help(ProductFlowInput command) {
        if (command == ProductFlowInput::Back) {
            screen_ = ProductFlowScreen::MainMenu;
            return {
                {ProductFlowEffectKind::DrawMainMenu,
                 main_menu_cursor_},
            };
        }
        if (command == ProductFlowInput::Confirm ||
            command == ProductFlowInput::Skip) {
            ++help_page_;
            if (help_page_ >= help_pages_) {
                help_page_ = 0;
                screen_ = ProductFlowScreen::MainMenu;
                return {
                    {ProductFlowEffectKind::DrawMainMenu,
                     main_menu_cursor_},
                };
            }
            return {
                {ProductFlowEffectKind::DrawHelpPage, help_page_},
            };
        }
        return {};
    }

    ProductFlowEffects input_level_select(
        ProductFlowInput command, uint16_t random_sample) {
        clamp_level();
        switch (command) {
        case ProductFlowInput::Left:
            if (selected_level_ >= 15) {
                selected_level_ =
                    static_cast<uint16_t>(selected_level_ - 15u);
            } else {
                selected_level_ = 0;
            }
            break;
        case ProductFlowInput::Right:
            selected_level_ =
                static_cast<uint16_t>(selected_level_ + 15u);
            clamp_level();
            break;
        case ProductFlowInput::Up:
            if (selected_level_ != 0) --selected_level_;
            break;
        case ProductFlowInput::Down:
            ++selected_level_;
            clamp_level();
            break;
        case ProductFlowInput::Back:
            return enter_main_menu(true);
        case ProductFlowInput::Confirm: {
            const uint16_t music_index =
                target_road_music_index(
                random_sample, last_road_music_index_,
                road_music_count_);
            last_road_music_index_ = music_index;
            current_song_ = static_cast<uint16_t>(
                first_road_music_song_ + music_index);
            screen_ = ProductFlowScreen::PlayerGameplay;
            return {
                {ProductFlowEffectKind::PlaySong, current_song_},
                {ProductFlowEffectKind::StartPlayerLevel,
                 selected_level_},
            };
        }
        default:
            break;
        }
        return {
            {ProductFlowEffectKind::DrawLevelSelect,
             selected_level_},
        };
    }

    ProductConfig config_;
    std::size_t help_pages_ = 3;
    uint16_t first_road_music_song_ = kDemoFirstRoadMusicSong;
    std::size_t road_music_count_ = kDemoRoadMusicCount;
    ProductFlowScreen screen_ = ProductFlowScreen::Intro;
    uint16_t main_menu_cursor_ = 0;
    uint16_t settings_cursor_ = 0;
    uint16_t selected_level_ = 0;
    uint16_t help_page_ = 0;
    int last_road_music_index_ = -1;
    uint16_t current_song_ = kIntroMusicSong;
    uint16_t menu_music_song_ = kDemoMenuMusicSong;
};

} // namespace skyroads
