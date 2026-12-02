#include <array>
#include <cstdint>
#include <iostream>

#include "gameplay_core.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

using Road =
    std::array<std::array<uint16_t, skyroads::kRoadLanes>, 16>;

uint16_t read_road(
    const Road& road, const skyroads::RoadCellResult& cell) {
    if (!cell.in_range ||
        cell.offset < skyroads::kRoadTableBase) {
        return 0;
    }
    const uint16_t relative =
        static_cast<uint16_t>(
            cell.offset - skyroads::kRoadTableBase);
    const unsigned row =
        relative / skyroads::kRoadRowBytes;
    const unsigned lane =
        (relative % skyroads::kRoadRowBytes) / 2u;
    return row < road.size() && lane < skyroads::kRoadLanes
        ? road[row][lane]
        : 0;
}

Road full_road(uint16_t word = 1) {
    Road road{};
    for (auto& row : road) row.fill(word);
    return road;
}

template <typename SoundBusy = skyroads::TimerSoundBusy>
skyroads::GameplayTickResult tick(
    const Road& road,
    const skyroads::GameplayState& state,
    const skyroads::GameplayPersistent& persistent,
    const skyroads::GameplayConfig& config,
    const skyroads::InputActions& input = {},
    SoundBusy sound_busy = {}) {
    return skyroads::gameplay_tick(
        state, persistent, config, input,
        [&](const skyroads::RoadCellResult& cell) {
            return read_road(road, cell);
        },
        [](uint16_t) { return uint16_t{0}; },
        [](uint16_t) { return uint16_t{32}; },
        sound_busy);
}

void test_initial_state_and_free_motion() {
    Road road = full_road();
    skyroads::GameplayConfig config;
    config.road_length = 16;
    skyroads::GameplayState state =
        skyroads::initial_gameplay_state(config);
    skyroads::GameplayPersistent persistent;
    state.forward_velocity = 0x1000;

    const auto result = tick(
        road, state, persistent, config);
    check(result.exit == skyroads::GameplayTickExit::Continue,
          "ordinary tick must continue");
    check(result.state.position.x == state.position.x + 0x1000u,
          "free tick must integrate forward velocity");
    check(result.state.position.y == state.position.y,
          "zero steering must preserve cross-road position");
    check(result.state.position.z == state.position.z,
          "road contact must hold the ship at deck height");
    check(result.persistent.on_ground == 1,
          "blocked downward motion must resolve as a landing");
    check(result.state.vertical_velocity == -115,
          "landing must retain the pre-bounce gravity velocity");
    check(result.state.oxygen == 29981,
          "oxygen decrement must use source integer order");
}

void test_speed_brake_supply_and_fire_slabs() {
    skyroads::GameplayConfig config;
    config.road_length = 16;
    skyroads::GameplayPersistent persistent;
    skyroads::GameplayState state =
        skyroads::initial_gameplay_state(config);
    state.forward_velocity = 0x1000;
    state.fuel = 100;
    state.oxygen = 200;

    Road road = full_road(skyroads::kSpeedSlab);
    auto speed = tick(road, state, persistent, config);
    check(speed.state.forward_velocity > state.forward_velocity,
          "speed slab must accelerate before movement");

    road = full_road(skyroads::kBrakeSlab);
    auto brake = tick(road, state, persistent, config);
    check(brake.state.forward_velocity < state.forward_velocity,
          "brake slab must slow before movement");
    check(brake.persistent.sticky == 1,
          "brake slab must select sticky steering integration");

    road = full_road(skyroads::kSuppliesSlab);
    auto supplies = tick(road, state, persistent, config);
    check(supplies.state.fuel <= skyroads::kMaxFuel &&
              supplies.state.fuel > 29000 &&
              supplies.state.oxygen <= skyroads::kMaxOxy &&
              supplies.state.oxygen > 29000,
          "supplies must refill before the common consumption tail");
    check(supplies.sfx.count == 1 &&
              supplies.sfx.events[0].event ==
                  skyroads::SfxEvent::Supplies,
          "supplies must emit its deterministic event");

    road = full_road(skyroads::kFireSlab);
    auto fire = tick(road, state, persistent, config);
    check(fire.state.crash == skyroads::CrashType::Explosion,
          "fire slab must select explosion crash");
    check(fire.state.burning_time == 2,
          "fire ignition must advance at the common tick tail");
    check(fire.sfx.count == 1 &&
              fire.sfx.events[0].event ==
                  skyroads::SfxEvent::Explosion,
          "fire must emit explosion exactly once");
}

void test_jump_latch_and_gravity() {
    Road road = full_road();
    skyroads::GameplayConfig config;
    config.road_length = 16;
    config.gravity = 8;
    skyroads::GameplayState state =
        skyroads::initial_gameplay_state(config);
    skyroads::GameplayPersistent persistent;
    skyroads::InputActions input;
    input.jump = true;
    input.steer = 1;

    const auto first = tick(
        road, state, persistent, config, input);
    check(first.persistent.jumping == 1,
          "ground jump must latch");
    check(first.state.vertical_velocity ==
              skyroads::kJumpImpulse +
                  state.vertical_acceleration,
          "jump impulse must receive gravity in the same tick");
    check(first.state.steering_angle ==
              skyroads::kNormalSteeringAngle,
          "steering must use the named semantic action");

    const auto held = tick(
        road, first.state, first.persistent, config, input);
    check(held.persistent.jumping == 1,
          "held jump must not retrigger or clear the latch");
    check(held.state.vertical_velocity <
              first.state.vertical_velocity,
          "gravity must continue to reduce upward velocity");
}

void test_road_end_is_an_explicit_exit() {
    Road road = full_road(0x0100);
    skyroads::GameplayConfig config;
    config.road_length = 4;
    skyroads::GameplayState state =
        skyroads::initial_gameplay_state(config);
    skyroads::GameplayPersistent persistent;
    state.position.x =
        skyroads::gameplay_detail::road_end_threshold(
            config.road_length);
    state.position.z = 0x2200;

    const auto result = skyroads::gameplay_tick(
        state, persistent, config, {},
        [&](const skyroads::RoadCellResult& cell) {
            return read_road(road, cell);
        },
        [](uint16_t) { return uint16_t{0}; },
        [](uint16_t) { return uint16_t{32}; });
    check(result.exit == skyroads::GameplayTickExit::RoadEnd,
          "inside the terminal tunnel must return the typed road-end exit");
}

void test_sound_busy_is_observed_at_bounce_point() {
    Road road = full_road();
    skyroads::GameplayConfig config;
    config.road_length = 16;
    skyroads::GameplayState state =
        skyroads::initial_gameplay_state(config);
    skyroads::GameplayPersistent persistent;
    state.position.z = 0x2900;
    state.vertical_velocity = -300;
    persistent.previous_target_height = 0x2800;
    persistent.on_ground = 0;

    const auto clear = tick(
        road, state, persistent, config, {},
        [](const skyroads::GameplayState&, const skyroads::GameplaySfxTape&) { return false; });
    check(clear.sfx.count == 1 &&
              clear.sfx.events[0].event ==
                  skyroads::SfxEvent::Bounce,
          "clear sound channel must emit landing bounce");

    const auto busy = tick(
        road, state, persistent, config, {},
        [](const skyroads::GameplayState&, const skyroads::GameplaySfxTape&) { return true; });
    check(busy.sfx.count == 0,
          "busy sound channel must suppress only the bounce event");
}

void test_bounce_uses_wrapped_16_bit_negation() {
    check(
        skyroads::gameplay_detail::damped_bounce(
            static_cast<int16_t>(-32768)) == -3276,
        "0x8000 bounce must wrap NEG before signed division");
    check(
        skyroads::gameplay_detail::damped_bounce(-300) == 150,
        "ordinary negative bounce must retain half its magnitude");
}

} // namespace

int main() {
    test_initial_state_and_free_motion();
    test_speed_brake_supply_and_fire_slabs();
    test_jump_latch_and_gravity();
    test_road_end_is_an_explicit_exit();
    test_sound_busy_is_observed_at_bounce_point();
    test_bounce_uses_wrapped_16_bit_negation();
    if (failures != 0) {
        std::cerr << failures << " gameplay-core test(s) failed\n";
        return 1;
    }
    std::cout << "PASS gameplay-core detached fixed-tick semantics\n";
    return 0;
}
