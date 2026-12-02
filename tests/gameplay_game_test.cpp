#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "gameplay_game.hpp"
#include "gameplay_completion_raster.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

enum class EventKind {
    BeginScratch,
    InstallInput,
    ResetDashboard,
    ResetPage,
    RestoreBackground,
    Gravity,
    JumpPose,
    TurnPose,
    OpeningShip,
    Fade,
    Session,
    SetPage,
    SwitchPage,
    CompletionScreen,
    CompletionMessage,
    Delay,
    UninstallInput,
    CenterMouse,
};

struct Event {
    EventKind kind{};
    std::vector<uint32_t> values;

    bool operator==(const Event& other) const {
        return kind == other.kind && values == other.values;
    }
};

struct FakeHost {
    std::vector<Event> events;
    uint16_t video_page = 0;
    uint16_t jump_pose = 2;
    uint16_t turn_pose = 1;

    // Minimal session-host controls for the complete composition test.
    uint16_t now = 0;
    bool escape = false;

    void add(
        EventKind kind,
        std::initializer_list<uint32_t> values = {}) {
        events.push_back({kind, values});
    }

    void begin_game_scratch() { add(EventKind::BeginScratch); }
    void install_game_input() { add(EventKind::InstallInput); }

    void reset_gameplay_dashboard(
        const skyroads::GameplayDashboardReset& reset) {
        add(EventKind::ResetDashboard, {
            reset.speed,
            reset.oxygen,
            reset.fuel,
            reset.distance,
            reset.adjusting,
            reset.warning_blink,
        });
    }

    void reset_gameplay_video_page() {
        video_page = 0;
        add(EventKind::ResetPage);
    }

    void restore_game_background(
        const skyroads::GameplayBackgroundRestore& restore) {
        add(EventKind::RestoreBackground, {
            static_cast<uint32_t>(restore.video_mode),
            static_cast<uint32_t>(restore.target),
            restore.x,
            restore.y,
            restore.width,
            restore.height,
        });
    }

    void draw_gravity_indicator(
        const skyroads::GameplayGravityIndicator& indicator) {
        add(EventKind::Gravity, {
            indicator.x,
            indicator.y,
            indicator.value,
            indicator.digits,
        });
    }

    uint16_t select_jump_pose(
        int16_t vertical_velocity, uint16_t height) {
        add(EventKind::JumpPose, {
            static_cast<uint16_t>(vertical_velocity),
            height,
        });
        return jump_pose;
    }

    uint16_t select_turn_pose(uint16_t cross_road_coordinate) {
        add(EventKind::TurnPose, {cross_road_coordinate});
        return turn_pose;
    }

    void draw_opening_ship(
        const skyroads::GameplayOpeningShip& opening) {
        add(EventKind::OpeningShip, {
            opening.screen_x,
            opening.screen_y,
            opening.screen_z,
            opening.sprite_index,
            opening.inside_tunnel ? 1u : 0u,
            opening.surface_relative_height,
            static_cast<uint32_t>(opening.video_mode),
        });
    }

    void fade_game_palette(
        skyroads::GameplayPaletteTransition transition,
        uint16_t ticks) {
        add(EventKind::Fade, {
            static_cast<uint32_t>(transition),
            ticks,
        });
    }

    uint16_t current_gameplay_video_page() const {
        return video_page;
    }

    void set_gameplay_video_page(uint16_t page) {
        video_page = page;
        add(EventKind::SetPage, {page});
    }

    void switch_pages() { add(EventKind::SwitchPage); }

    void initialize_completion_screen() {
        add(EventKind::CompletionScreen);
    }

    void draw_completion_message(
        const skyroads::GameplayCompletionDisplay& display) {
        add(EventKind::CompletionMessage, {
            static_cast<uint32_t>(display.message),
            display.x,
            display.y,
            display.color,
        });
    }

    void delay_ticks(uint16_t ticks) {
        add(EventKind::Delay, {ticks});
    }

    void uninstall_game_input() {
        add(EventKind::UninstallInput);
    }

    // GameplaySession seam.
    uint16_t clock() { return now; }
    void set_clock(uint16_t value) { now = value; }
    void center_mouse(uint16_t x, uint16_t y) {
        add(EventKind::CenterMouse, {x, y});
    }
    bool pause_key() { return false; }
    bool any_key() { return false; }
    bool escape_key() { return escape; }
    void display_frame(
        const skyroads::GameplayState&, bool) {}
    void display_controls(
        const skyroads::GameplayState&) {}
    skyroads::InputActions read_controls() { return {}; }
    bool sound_busy(const skyroads::GameplayState&, const skyroads::GameplaySfxTape&) {
        return false;
    }
    void emit_sfx(
        const skyroads::GameplaySfxEmission&) {}
};

skyroads::GameplaySessionResult result_for(
    skyroads::CrashType crash) {
    if (crash == skyroads::CrashType::None) {
        return skyroads::gameplay_complete_result();
    }
    if (crash == skyroads::CrashType::Abort) {
        return skyroads::gameplay_abort_result();
    }
    return skyroads::gameplay_crash_result(crash);
}

void check_event(
    const Event& actual, EventKind kind,
    std::initializer_list<uint32_t> values,
    const std::string& label) {
    check(
        actual == Event{kind, values},
        label);
}

std::size_t find_event(
    const std::vector<Event>& events, EventKind kind) {
    for (std::size_t i = 0; i != events.size(); ++i) {
        if (events[i].kind == kind) return i;
    }
    return events.size();
}

void test_helpers() {
    const auto reset = skyroads::gameplay_dashboard_reset();
    check(
        reset.speed == 0 && reset.oxygen == 0 &&
            reset.fuel == 0 && reset.distance == 0 &&
            reset.adjusting == 0xFFFF &&
            reset.warning_blink == 0,
        "dashboard reset must reproduce all six target cache words");
    check(
        skyroads::gameplay_gravity_indicator_value(4) == 100 &&
            skyroads::gameplay_gravity_indicator_value(20) == 1700,
        "gravity indicator must retain the target arithmetic");
    check(
        skyroads::gameplay_gravity_indicator_value(0) == 65236,
        "gravity indicator must retain 16-bit underflow/wrap");
    check(
        skyroads::gameplay_opening_sprite_index(1, 2) == 29,
        "opening sprite formula must retain jump/turn ordering");
    const auto vga_background =
        skyroads::gameplay_background_restore(
            skyroads::GameplayVideoMode::VgaLinear,
            skyroads::GameplayBackgroundTarget::Primary);
    const auto ega_background =
        skyroads::gameplay_background_restore(
            skyroads::GameplayVideoMode::EgaPlanar,
            skyroads::GameplayBackgroundTarget::Secondary);
    check(
        vga_background.x == 0 &&
            vga_background.y == 138 &&
            vga_background.width == 320 &&
            vga_background.height == 62,
        "VGA restoration must name the dashboard rectangle");
    check(
        ega_background.x == 0 &&
            ega_background.y == 0 &&
            ega_background.width == 320 &&
            ega_background.height == 200,
        "EGA restoration must name a complete page");

    const auto road =
        skyroads::gameplay_completion_display(false);
    const auto end =
        skyroads::gameplay_completion_display(true);
    check(
        road.message ==
                skyroads::GameplayCompletionMessage::RoadCompleted &&
            road.x == 104 && road.y == 80 && road.color == 99,
        "ordinary completion descriptor must be exact");
    check(
        end.message ==
                skyroads::GameplayCompletionMessage::TheEnd &&
            end.x == 132 && end.y == 80 && end.color == 99,
        "final-road completion descriptor must be exact");
    check(
        std::strcmp(
            skyroads::gameplay_completion_text(road.message),
            "Road Completed") == 0 &&
            std::strcmp(
                skyroads::gameplay_completion_text(end.message),
                "The End") == 0,
        "completion strings must follow target capitalization");

    skyroads::IndexedFrame completion{};
    completion.fill(7);
    skyroads::draw_gameplay_completion_text(
        completion, road,
        skyroads::gameplay_completion_text(road.message));
    const std::size_t road_pixels = static_cast<std::size_t>(
        std::count(
            completion.begin(), completion.end(), uint8_t{99}));
    check(
        road_pixels == 289 &&
            completion[80u * 320u + 104u] == 99 &&
            completion[80u * 320u + 110u] == 7 &&
            completion[87u * 320u + 104u] == 7 &&
            completion[67u * 320u + 82u] == 7,
        "completion raster must preserve the gameplay page and use "
        "the transparent BIOS 8x8 glyph");

    completion.fill(7);
    skyroads::draw_gameplay_completion_text(
        completion, end,
        skyroads::gameplay_completion_text(end.message));
    check(
        std::count(
            completion.begin(), completion.end(), uint8_t{99}) == 145,
        "final-road completion must use the exact BIOS glyph raster");
}

void test_vga_completed_shell() {
    FakeHost host;
    skyroads::GameplayConfig config;
    config.gravity = 8;
    skyroads::GameplayGameRequest request;
    request.video_mode = skyroads::GameplayVideoMode::VgaLinear;
    request.entry_words = {0x1111, 0x2222, 0x3333};

    bool runner_called = false;
    const skyroads::GameplayGameOutcome outcome =
        skyroads::run_gameplay_game_parent(
            request,
            config,
            host,
            [&](skyroads::GameplaySession& session) {
                runner_called = true;
                check(
                    session.persistent.jump_start_height ==
                            0x1111 &&
                        session.persistent.sink_distance ==
                            0x2222 &&
                        session.persistent.previous_target_height ==
                            0x3333,
                    "entry stack words must reach session initialization");
                check(
                    session.gameplay.vertical_acceleration == -115,
                    "session initialization must happen inside game parent");
                host.add(EventKind::Session, {0, 0});
                session.gameplay.position.x = 0x12345678;
                return skyroads::gameplay_complete_result();
            });

    check(runner_called, "game parent must invoke its session");
    check(
        outcome.result.exit ==
                skyroads::GameplaySessionExit::RoadCompleted &&
            outcome.result.target_return_value() == 0,
        "game parent must preserve a completion result");
    check(
        outcome.session.gameplay.position.x == 0x12345678,
        "game parent must return final session state");
    check(host.events.size() == 16, "VGA completion event count");
    if (host.events.size() != 16) return;

    check_event(host.events[0], EventKind::BeginScratch, {},
                "VGA event 0");
    check_event(host.events[1], EventKind::InstallInput, {},
                "VGA event 1");
    check_event(host.events[2], EventKind::ResetDashboard,
                {0, 0, 0, 0, 0xFFFF, 0}, "VGA event 2");
    check_event(host.events[3], EventKind::ResetPage, {},
                "VGA event 3");
    check_event(host.events[4], EventKind::RestoreBackground,
                {0, 0, 0, 138, 320, 62}, "VGA event 4");
    check_event(host.events[5], EventKind::Gravity,
                {96, 156, 500, 4}, "VGA event 5");
    check_event(host.events[6], EventKind::JumpPose,
                {0, skyroads::kGameplayGround}, "VGA event 6");
    check_event(host.events[7], EventKind::TurnPose,
                {0x8000}, "VGA event 7");
    check_event(host.events[8], EventKind::OpeningShip,
                {256, 24, 80, 29, 1, 0, 0}, "VGA event 8");
    check_event(host.events[9], EventKind::Fade,
                {0, 36}, "VGA event 9");
    check_event(host.events[10], EventKind::Session,
                {0, 0}, "VGA event 10");
    check_event(host.events[11], EventKind::CompletionScreen, {},
                "VGA event 11");
    check_event(host.events[12], EventKind::CompletionMessage,
                {0, 104, 80, 99}, "VGA event 12");
    check_event(host.events[13], EventKind::Delay,
                {27}, "VGA event 13");
    check_event(host.events[14], EventKind::Fade,
                {1, 36}, "VGA event 14 fade");
    check_event(host.events[15], EventKind::UninstallInput,
                {}, "VGA event 15 teardown");
    check(
        find_event(host.events, EventKind::UninstallInput) ==
            host.events.size() - 1,
        "input teardown must be last");
}

void test_ega_abort_and_page_normalization() {
    FakeHost host;
    skyroads::GameplayConfig config;
    skyroads::GameplayGameRequest request;
    request.video_mode = skyroads::GameplayVideoMode::EgaPlanar;

    const auto outcome = skyroads::run_gameplay_game_parent(
        request,
        config,
        host,
        [&](skyroads::GameplaySession&) {
            host.add(EventKind::Session, {7, 1});
            host.video_page = 1;
            return skyroads::gameplay_abort_result();
        });

    check(
        outcome.result.target_return_value() == 7,
        "abort result must survive the wrapper");
    check(host.video_page == 0, "nonzero page must be normalized");
    check(
        find_event(host.events, EventKind::CompletionScreen) ==
            host.events.size(),
        "abort must not draw a completion screen");

    const std::size_t first_background =
        find_event(host.events, EventKind::RestoreBackground);
    check(
        first_background + 1 < host.events.size(),
        "EGA must have two background targets");
    if (first_background + 1 < host.events.size()) {
        check_event(
            host.events[first_background],
            EventKind::RestoreBackground,
            {1, 0, 0, 0, 320, 200},
            "EGA primary background");
        check_event(
            host.events[first_background + 1],
            EventKind::RestoreBackground,
            {1, 1, 0, 0, 320, 200},
            "EGA secondary background");
    }

    const std::size_t session =
        find_event(host.events, EventKind::Session);
    check(
        session + 2 < host.events.size(),
        "normalization events must follow session");
    if (session + 2 < host.events.size()) {
        check_event(host.events[session + 1], EventKind::SetPage,
                    {0}, "page write precedes switch");
        check_event(host.events[session + 2], EventKind::SwitchPage,
                    {}, "page switch follows page write");
    }
}

void test_final_message_and_nonzero_results() {
    skyroads::GameplayConfig config;
    for (uint16_t value = 1; value <= 7; ++value) {
        FakeHost host;
        skyroads::GameplayGameRequest request;
        const auto crash =
            static_cast<skyroads::CrashType>(value);
        const auto outcome = skyroads::run_gameplay_game_parent(
            request,
            config,
            host,
            [&](skyroads::GameplaySession&) {
                host.add(EventKind::Session, {value, 0});
                return result_for(crash);
            });
        check(
            outcome.result.target_return_value() == value,
            "all nonzero target result values must survive");
        check(
            find_event(host.events, EventKind::CompletionScreen) ==
                host.events.size(),
            "nonzero result must skip completion presentation");
    }

    FakeHost host;
    skyroads::GameplayGameRequest request;
    request.final_road = true;
    host.video_page = 1;
    (void)skyroads::run_gameplay_game_parent(
        request,
        config,
        host,
        [&](skyroads::GameplaySession&) {
            host.add(EventKind::Session, {0, 1});
            host.video_page = 1;
            return skyroads::gameplay_complete_result();
        });
    const std::size_t message =
        find_event(host.events, EventKind::CompletionMessage);
    check(message < host.events.size(), "final message must be drawn");
    if (message < host.events.size()) {
        check_event(host.events[message],
                    EventKind::CompletionMessage,
                    {1, 132, 80, 99},
                    "final message descriptor");
    }
}

void test_complete_composition() {
    FakeHost host;
    host.escape = true;
    skyroads::GameplayConfig config;
    config.road_length = 64;
    skyroads::GameplayGameRequest request;
    request.control_device =
        skyroads::GameplayControlDevice::Mouse;

    unsigned road_reads = 0;
    const auto outcome = skyroads::run_gameplay_game(
        request,
        config,
        host,
        [&](const skyroads::RoadCellResult&) {
            ++road_reads;
            return uint16_t{1};
        },
        [](uint16_t) { return uint16_t{0}; },
        [](uint16_t) { return uint16_t{32}; });

    check(
        outcome.result.exit ==
                skyroads::GameplaySessionExit::Aborted &&
            outcome.result.target_return_value() == 7,
        "complete composition must return session abort");
    check(
        road_reads == 0,
        "Escape gate must return before the first fixed tick");
    const std::size_t fade_in =
        find_event(host.events, EventKind::Fade);
    const std::size_t centered =
        find_event(host.events, EventKind::CenterMouse);
    check(
        fade_in < centered,
        "session setup (including mouse center) must follow fade-in");
    check(
        find_event(host.events, EventKind::UninstallInput) ==
            host.events.size() - 1,
        "complete composition must uninstall input");
}

} // namespace

int main() {
    test_helpers();
    test_vga_completed_shell();
    test_ega_abort_and_page_normalization();
    test_final_message_and_nonzero_results();
    test_complete_composition();

    if (failures != 0) {
        std::cerr << failures
                  << " gameplay-game assertion(s) failed\n";
        return 1;
    }
    std::cout
        << "PASS gameplay_game: target-order setup, VGA/EGA background, "
           "opening ship, all result values, page normalization, "
           "completion variants, teardown, and full session composition\n";
    return 0;
}
