#include <array>
#include <cstdint>
#include <iostream>
#include <vector>

#include "gameplay_session.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

using Road =
    std::array<std::array<uint16_t, skyroads::kRoadLanes>, 64>;

Road full_road(uint16_t word = 1) {
    Road road{};
    for (auto& row : road) row.fill(word);
    return road;
}

uint16_t read_road(
    const Road& road, const skyroads::RoadCellResult& cell) {
    if (!cell.in_range ||
        cell.offset < skyroads::kRoadTableBase) {
        return 0;
    }
    const uint16_t relative = static_cast<uint16_t>(
        cell.offset - skyroads::kRoadTableBase);
    const unsigned row =
        relative / skyroads::kRoadRowBytes;
    const unsigned lane =
        (relative % skyroads::kRoadRowBytes) / 2u;
    return row < road.size() &&
                   lane < skyroads::kRoadLanes
        ? road[row][lane]
        : 0;
}

struct FakeHost {
    uint16_t now = 0;
    uint16_t normal_after_display = 1;
    bool advance_normal_display = true;
    bool road_clock_mode = false;
    bool enable_road_mode_on_zero = false;
    int road_reads_before_increment = -1;
    bool sound_is_busy = false;
    bool drift_clock_during_pause = false;

    std::vector<bool> pause_values;
    std::vector<bool> any_values;
    std::vector<bool> escape_values;
    std::vector<skyroads::InputActions> control_values;
    std::vector<uint16_t> clock_writes;
    std::vector<bool> sticky_values;
    std::vector<skyroads::GameplaySfxEmission> sfx;

    std::size_t pause_cursor = 0;
    std::size_t any_cursor = 0;
    std::size_t escape_cursor = 0;
    std::size_t control_cursor = 0;
    unsigned mouse_centers = 0;
    unsigned display_frames = 0;
    unsigned control_displays = 0;
    unsigned page_switches = 0;
    unsigned control_reads = 0;

    uint16_t clock() {
        if (road_clock_mode &&
            road_reads_before_increment >= 0) {
            if (road_reads_before_increment == 0) {
                ++now;
                road_reads_before_increment = -1;
            } else {
                --road_reads_before_increment;
            }
        }
        return now;
    }

    void set_clock(uint16_t value) {
        now = value;
        clock_writes.push_back(value);
        if (value == 0 && enable_road_mode_on_zero) {
            road_clock_mode = true;
        }
    }

    void center_mouse(uint16_t x, uint16_t y) {
        check(
            x == skyroads::kGameplayMouseCenterX &&
                y == skyroads::kGameplayMouseCenterY,
            "mouse centering must use target coordinates");
        ++mouse_centers;
    }

    bool pause_key() {
        return next_bool(pause_values, pause_cursor);
    }

    bool any_key() {
        if (drift_clock_during_pause) now = 20;
        return next_bool(any_values, any_cursor);
    }

    bool escape_key() {
        return next_bool(escape_values, escape_cursor);
    }

    void display_frame(
        const skyroads::GameplayState&, bool sticky) {
        ++display_frames;
        sticky_values.push_back(sticky);
        if (road_clock_mode) {
            // display_road_end captures Time after display, then waits for
            // one subsequent change.
            road_reads_before_increment = 1;
        }
    }

    void display_controls(
        const skyroads::GameplayState&) {
        ++control_displays;
        if (advance_normal_display) {
            now = normal_after_display;
        }
    }

    void switch_pages() { ++page_switches; }

    skyroads::InputActions read_controls() {
        ++control_reads;
        if (control_cursor < control_values.size()) {
            return control_values[control_cursor++];
        }
        return {};
    }

    bool sound_busy(const skyroads::GameplayState&, const skyroads::GameplaySfxTape&) {
        return sound_is_busy;
    }

    void emit_sfx(
        const skyroads::GameplaySfxEmission& emission) {
        sfx.push_back(emission);
    }

private:
    static bool next_bool(
        const std::vector<bool>& values,
        std::size_t& cursor) {
        if (cursor >= values.size()) return false;
        return values[cursor++];
    }
};

template <typename Host>
skyroads::GameplaySessionResult run(
    skyroads::GameplaySession& session,
    const skyroads::GameplayConfig& config,
    skyroads::GameplayControlDevice device,
    Host& host,
    const Road& road) {
    return skyroads::run_gameplay_session(
        session,
        config,
        device,
        host,
        [&](const skyroads::RoadCellResult& cell) {
            return read_road(road, cell);
        },
        [](uint16_t) { return uint16_t{0}; },
        [](uint16_t) { return uint16_t{32}; });
}

void test_initialization_and_entry_words() {
    skyroads::GameplayConfig config;
    config.gravity = 8;
    const skyroads::GameplaySessionEntryWords entry{
        0x1111, 0x2222, 0x3333};
    const auto session =
        skyroads::initialize_gameplay_session(config, entry);

    check(
        session.gameplay.position.x ==
                skyroads::kGameplayStart &&
            session.gameplay.position.y == 0x8000 &&
            session.gameplay.position.z ==
                skyroads::kGameplayGround,
        "initial coordinates must match game_body");
    check(
        session.gameplay.vertical_acceleration == -115,
        "initial z acceleration must preserve target integer order");
    check(
        session.gameplay.forward_velocity == 0 &&
            session.gameplay.steering_angle == 0 &&
            session.gameplay.sink_velocity == 0 &&
            session.gameplay.vertical_velocity == 0 &&
            session.gameplay.jump_velocity_adjustment == 0,
        "initial motion must be clear");
    check(
        session.gameplay.fuel == skyroads::kMaxFuel &&
            session.gameplay.oxygen == skyroads::kMaxOxy &&
            session.gameplay.crash ==
                skyroads::CrashType::None &&
            session.gameplay.crash_time == 0 &&
            session.gameplay.burning_time == 0,
        "initial resources and crash state must match target");
    check(
        session.persistent.on_ground == 1 &&
            session.persistent.slippery == 0 &&
            session.persistent.sticky == 0 &&
            session.persistent.jumping == 0 &&
            session.persistent.jump_adjusted == 0,
        "initialized persistent latches must match target");
    check(
        session.persistent.jump_start_height == 0x1111 &&
            session.persistent.sink_distance == 0x2222 &&
            session.persistent.previous_target_height == 0x3333,
        "read-before-write target words must come from explicit entry");
    check(
        session.computed_time == 0 &&
            session.frame_time == 0 &&
            session.last_demo_controls == 0 &&
            session.previous_warning_blink == 0 &&
            session.gameplay.clock == 0 &&
            session.gameplay.sound_started_at == 0,
        "session timers and demo cursor must initialize to zero");
}

void test_warning_sfx_rising_edges_are_session_owned() {
    skyroads::GameplayConfig config;
    auto session =
        skyroads::initialize_gameplay_session(config);
    session.gameplay.crash = skyroads::CrashType::FuelOut;
    session.gameplay.fuel = 0;
    FakeHost host;

    session.gameplay.clock = 4;
    skyroads::update_gameplay_warning(session, host);
    check(
        host.sfx.empty() &&
            session.previous_warning_blink == 0,
        "warning blink must remain off through Time%9 == 4");

    session.gameplay.clock = 5;
    skyroads::update_gameplay_warning(session, host);
    check(
        host.sfx.size() == 1 &&
            host.sfx[0].event == skyroads::SfxEvent::FuelOut &&
            host.sfx[0].clock == 5 &&
            host.sfx[0].crash ==
                skyroads::CrashType::FuelOut &&
            session.gameplay.sound_started_at == 5,
        "fuel warning rising edge must emit selector 3 and stamp Time");

    session.gameplay.clock = 8;
    skyroads::update_gameplay_warning(session, host);
    check(
        host.sfx.size() == 1,
        "steady on phase must not repeat warning SFX");
    session.gameplay.clock = 9;
    skyroads::update_gameplay_warning(session, host);
    check(
        session.previous_warning_blink == 0,
        "falling edge must update the session latch");

    session.gameplay.crash = skyroads::CrashType::OxygenOut;
    session.gameplay.oxygen = 0;
    session.gameplay.clock = 14;
    skyroads::update_gameplay_warning(session, host);
    check(
        host.sfx.size() == 2 &&
            host.sfx[1].event == skyroads::SfxEvent::FuelOut &&
            host.sfx[1].clock == 14 &&
            host.sfx[1].crash ==
                skyroads::CrashType::OxygenOut &&
            session.gameplay.sound_started_at == 14,
        "oxygen warning must share selector 3 and rising-edge rule");
}

void test_terminal_gate_boundaries() {
    skyroads::GameplayState state;
    state.crash = skyroads::CrashType::Wall;
    state.burning_time = 42;
    check(
        !skyroads::gameplay_session_terminal(state),
        "burning time 42 must not terminate");
    state.burning_time = 43;
    check(
        skyroads::gameplay_session_terminal(state),
        "burning time 43 must terminate");
    state.burning_time = 0;
    check(
        skyroads::gameplay_session_terminal(state),
        "zero burning time must leave the first gate open");

    state.crash = skyroads::CrashType::FuelOut;
    state.crash_time = 107;
    check(
        !skyroads::gameplay_session_terminal(state),
        "crash time 107 must not terminate fuel-out");
    state.crash_time = 108;
    check(
        skyroads::gameplay_session_terminal(state),
        "crash time 108 must terminate fuel-out");

    state.crash = skyroads::CrashType::Hole;
    state.crash_time = 0;
    state.burning_time = 1;
    check(
        !skyroads::gameplay_session_terminal(state),
        "a burning hole must still wait through explosion frames");
    state.burning_time = 43;
    check(
        skyroads::gameplay_session_terminal(state),
        "a burning hole must terminate after explosion frames");
}

void test_non_demo_input_once_per_displayed_frame() {
    skyroads::GameplayConfig config;
    config.road_length = 64;
    auto session =
        skyroads::initialize_gameplay_session(config);
    FakeHost host;
    host.normal_after_display = 3;
    host.escape_values = {false, true};
    host.control_values = {
        skyroads::InputActions{1, 0, false}};

    const auto result = run(
        session, config,
        skyroads::GameplayControlDevice::Keyboard,
        host, full_road());
    check(
        result.exit == skyroads::GameplaySessionExit::Aborted,
        "fixture must leave through direct Escape");
    check(
        session.computed_time == 3,
        "three ticks of debt must be computed");
    check(
        host.control_reads == 1,
        "non-demo controls must be sampled once per frame");
    check(
        host.display_frames == 1 &&
            host.control_displays == 1 &&
            host.page_switches == 1,
        "one outer frame must display HUD and switch once");
}

void test_demo_input_once_per_fixed_tick() {
    skyroads::GameplayConfig config;
    config.road_length = 64;
    auto session =
        skyroads::initialize_gameplay_session(config);
    FakeHost host;
    host.normal_after_display = 3;
    host.escape_values = {false, true};
    host.control_values = {
        {}, {}, {},
    };

    const auto result = run(
        session, config,
        skyroads::GameplayControlDevice::Demo,
        host, full_road());
    check(
        result.exit == skyroads::GameplaySessionExit::Aborted,
        "demo fixture must leave through direct Escape");
    check(
        session.computed_time == 3,
        "demo must process the complete tick debt");
    check(
        host.control_reads == 3,
        "demo controls must be sampled for every fixed tick");
}

void test_timer_wrap_resets_tick_debt() {
    skyroads::GameplayConfig config;
    config.road_length = 64;
    auto session =
        skyroads::initialize_gameplay_session(config);
    session.computed_time = 5;
    session.gameplay.clock = 3;

    FakeHost host;
    host.now = 3;
    host.normal_after_display = 1;
    host.escape_values = {false, true};

    const auto result = run(
        session, config,
        skyroads::GameplayControlDevice::Keyboard,
        host, full_road());
    check(
        result.exit == skyroads::GameplaySessionExit::Aborted,
        "timer-wrap fixture must exit");
    check(
        !host.clock_writes.empty() &&
            host.clock_writes.front() == 0,
        "wrapped timer must be reset to zero");
    check(
        session.computed_time == 1,
        "debt must restart at zero after timer wrap");
}

void test_pause_resume_restores_captured_time() {
    skyroads::GameplayConfig config;
    config.road_length = 64;
    auto session =
        skyroads::initialize_gameplay_session(config);
    session.computed_time = 5;
    session.gameplay.clock = 5;

    FakeHost host;
    host.now = 5;
    host.normal_after_display = 6;
    host.pause_values = {true, false};
    host.any_values = {false, true, true, false};
    host.escape_values = {false, false, true};
    host.drift_clock_during_pause = true;

    const auto result = run(
        session, config,
        skyroads::GameplayControlDevice::Keyboard,
        host, full_road());
    check(
        result.exit == skyroads::GameplaySessionExit::Aborted,
        "resumed session must reach the next Escape gate");
    check(
        !host.clock_writes.empty() &&
            host.clock_writes.front() == 5,
        "pause time must be restored to the captured frame time");
    check(
        session.computed_time == 6,
        "elapsed pause time must not become tick debt");
}

void test_pause_escape_aborts_before_display() {
    skyroads::GameplayConfig config;
    auto session =
        skyroads::initialize_gameplay_session(config);
    FakeHost host;
    host.pause_values = {true, false};
    host.any_values = {true};
    host.escape_values = {true};

    const auto result = run(
        session, config,
        skyroads::GameplayControlDevice::Keyboard,
        host, full_road());
    check(
        result.exit == skyroads::GameplaySessionExit::Aborted &&
            result.target_return_value() == 7,
        "Escape selected from pause must return target ABORT");
    check(
        host.display_frames == 0 &&
            host.control_displays == 0,
        "pause Escape must return before display");
}

void test_mouse_centering_precedes_abort() {
    skyroads::GameplayConfig config;
    auto session =
        skyroads::initialize_gameplay_session(config);
    FakeHost host;
    host.escape_values = {true};

    const auto result = run(
        session, config,
        skyroads::GameplayControlDevice::Mouse,
        host, full_road());
    check(
        result.exit == skyroads::GameplaySessionExit::Aborted,
        "mouse fixture must abort");
    check(
        host.mouse_centers == 1,
        "mouse sessions must center the pointer once");
}

void test_road_end_complete_and_abort_contract() {
    skyroads::GameplayConfig config;
    auto completed =
        skyroads::initialize_gameplay_session(config);
    completed.gameplay.position.x = 0x12340000;
    completed.gameplay.position.z = 0x2800;
    completed.gameplay.forward_velocity = 0x0100;

    FakeHost complete_host;
    complete_host.road_clock_mode = true;
    complete_host.advance_normal_display = false;
    const auto complete_result =
        skyroads::run_gameplay_road_end(
            completed, complete_host);
    check(
        complete_result.exit ==
                skyroads::GameplaySessionExit::RoadCompleted &&
            complete_result.target_return_value() == 0,
        "72-tick road transition must return target NO_CRASH");
    check(
        completed.gameplay.position.z == 0 &&
            completed.gameplay.clock == 72,
        "road transition must reset height/time then reach 72");
    check(
        complete_host.display_frames == 72 &&
            complete_host.page_switches == 72,
        "road transition must display and switch once per tick");
    check(
        completed.gameplay.position.x ==
            0x12340000u + 72u * 0x0100u,
        "road transition must advance x by vx every iteration");

    auto aborted =
        skyroads::initialize_gameplay_session(config);
    aborted.gameplay.position.x = 0x22220000;
    aborted.gameplay.forward_velocity = 0x0200;
    FakeHost abort_host;
    abort_host.road_clock_mode = true;
    abort_host.advance_normal_display = false;
    abort_host.escape_values = {false, false, true};
    const auto abort_result =
        skyroads::run_gameplay_road_end(aborted, abort_host);
    check(
        abort_result.exit ==
                skyroads::GameplaySessionExit::Aborted &&
            abort_result.target_return_value() == 7,
        "road transition Escape must return target ABORT");
    check(
        abort_host.display_frames == 2 &&
            aborted.gameplay.position.x ==
                0x22220000u + 2u * 0x0200u,
        "road abort must retain only completed transition advances");
}

void test_tick_road_end_composes_into_transition() {
    skyroads::GameplayConfig config;
    config.road_length = 4;
    auto session =
        skyroads::initialize_gameplay_session(config);
    session.gameplay.position.x =
        skyroads::gameplay_detail::road_end_threshold(
            config.road_length);

    FakeHost host;
    host.normal_after_display = 1;
    host.enable_road_mode_on_zero = true;
    // First read is the normal outer Escape gate; second is the first
    // road-end transition Escape gate.
    host.escape_values = {false, true};
    const auto result = run(
        session, config,
        skyroads::GameplayControlDevice::Keyboard,
        host, full_road(0x0100));
    check(
        result.exit == skyroads::GameplaySessionExit::Aborted,
        "tick RoadEnd must enter the transition contract");
    check(
        session.gameplay.position.z == 0 &&
            !host.clock_writes.empty() &&
            host.clock_writes.back() == 0,
        "composed road transition must reset z and Time");
    check(
        session.computed_time == 0,
        "RoadEnd exits before computed_time increments");
}

} // namespace

int main() {
    test_initialization_and_entry_words();
    test_warning_sfx_rising_edges_are_session_owned();
    test_terminal_gate_boundaries();
    test_non_demo_input_once_per_displayed_frame();
    test_demo_input_once_per_fixed_tick();
    test_timer_wrap_resets_tick_debt();
    test_pause_resume_restores_captured_time();
    test_pause_escape_aborts_before_display();
    test_mouse_centering_precedes_abort();
    test_road_end_complete_and_abort_contract();
    test_tick_road_end_composes_into_transition();

    if (failures != 0) {
        std::cerr << failures
                  << " gameplay session test(s) failed\n";
        return 1;
    }
    std::cout
        << "PASS gameplay_session: initialization, input cadence, "
           "tick debt, pause/abort, terminal gates, and road-end "
           "transition agree\n";
    return 0;
}
