// Detached semantic replay tape consumed by the native product.
//
// PortForge exports only explicit gameplay boundary values from a
// provenance-bound oracle replay.  Expected states are assertions: playback
// never copies them into the authoritative candidate state.
#pragma once

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "gameplay_core.hpp"

namespace skyroads {

inline constexpr const char* kProductReplayTargetSha256 =
    "ce1b1ec1688eb853b6fbb11614793d8c4bef563b0d31e5cbd76cd1801832ec0f";

struct ProductReplayTick {
    uint64_t target_frame = 0;
    uint16_t clock_before = 0;
    InputActions input{};
    GameplayTickExit expected_exit = GameplayTickExit::Continue;
    GameplayState expected_state{};
    GameplayPersistent expected_persistent{};
};

struct ProductReplayTape {
    std::string target_sha256;
    std::size_t playable_level = 0;
    GameplayConfig config{};
    GameplayState initial_state{};
    GameplayPersistent initial_persistent{};
    std::vector<ProductReplayTick> ticks;
};

namespace product_replay_detail {

inline void require_tag(
    std::istream& input, const char* expected) {
    std::string actual;
    if (!(input >> actual) || actual != expected) {
        throw std::runtime_error(
            std::string("native replay expected tag ") + expected);
    }
}

template <typename T>
inline T checked_integer(
    long long value, const char* field) {
    if (value < static_cast<long long>(
                    std::numeric_limits<T>::min()) ||
        value > static_cast<long long>(
                    std::numeric_limits<T>::max())) {
        throw std::out_of_range(
            std::string("native replay field out of range: ") + field);
    }
    return static_cast<T>(value);
}

inline void read_state(
    std::istream& input, GameplayState& state) {
    unsigned long long position_x = 0;
    long long position_y = 0;
    long long position_z = 0;
    long long forward_velocity = 0;
    long long steering_angle = 0;
    long long sink_velocity = 0;
    long long vertical_velocity = 0;
    long long jump_velocity_adjustment = 0;
    long long current_jump_adjusted = 0;
    long long fuel = 0;
    long long oxygen = 0;
    long long crash = 0;
    long long crash_time = 0;
    long long burning_time = 0;
    long long vertical_acceleration = 0;
    long long clock = 0;
    long long sound_started_at = 0;
    if (!(input >>
          position_x >> position_y >> position_z >>
          forward_velocity >> steering_angle >>
          sink_velocity >> vertical_velocity >>
          jump_velocity_adjustment >> current_jump_adjusted >>
          fuel >> oxygen >> crash >> crash_time >>
          burning_time >> vertical_acceleration >> clock >>
          sound_started_at)) {
        throw std::runtime_error(
            "native replay contains a truncated gameplay state");
    }
    if (position_x > UINT32_MAX) {
        throw std::out_of_range(
            "native replay position.x is out of range");
    }
    state.position.x = static_cast<uint32_t>(position_x);
    state.position.y =
        checked_integer<uint16_t>(position_y, "position.y");
    state.position.z =
        checked_integer<uint16_t>(position_z, "position.z");
    state.forward_velocity =
        checked_integer<int32_t>(
            forward_velocity, "forward_velocity");
    state.steering_angle =
        checked_integer<int16_t>(
            steering_angle, "steering_angle");
    state.sink_velocity =
        checked_integer<int16_t>(
            sink_velocity, "sink_velocity");
    state.vertical_velocity =
        checked_integer<int16_t>(
            vertical_velocity, "vertical_velocity");
    state.jump_velocity_adjustment =
        checked_integer<int32_t>(
            jump_velocity_adjustment,
            "jump_velocity_adjustment");
    state.current_jump_adjusted =
        checked_integer<uint16_t>(
            current_jump_adjusted,
            "current_jump_adjusted");
    state.fuel = checked_integer<uint16_t>(fuel, "fuel");
    state.oxygen = checked_integer<uint16_t>(oxygen, "oxygen");
    state.crash = static_cast<CrashType>(
        checked_integer<uint16_t>(crash, "crash"));
    state.crash_time =
        checked_integer<uint16_t>(crash_time, "crash_time");
    state.burning_time =
        checked_integer<uint16_t>(burning_time, "burning_time");
    state.vertical_acceleration =
        checked_integer<int16_t>(
            vertical_acceleration, "vertical_acceleration");
    state.clock = checked_integer<uint16_t>(clock, "clock");
    state.sound_started_at =
        checked_integer<uint16_t>(
            sound_started_at, "sound_started_at");
}

inline void read_persistent(
    std::istream& input,
    GameplayPersistent& persistent) {
    long long values[8]{};
    for (long long& value : values) {
        if (!(input >> value)) {
            throw std::runtime_error(
                "native replay contains truncated persistent state");
        }
    }
    persistent.jump_adjusted =
        checked_integer<uint16_t>(values[0], "jump_adjusted");
    persistent.jumping =
        checked_integer<uint16_t>(values[1], "jumping");
    persistent.jump_start_height =
        checked_integer<uint16_t>(values[2], "jump_start_height");
    persistent.on_ground =
        checked_integer<uint16_t>(values[3], "on_ground");
    persistent.slippery =
        checked_integer<uint16_t>(values[4], "slippery");
    persistent.sticky =
        checked_integer<uint16_t>(values[5], "sticky");
    persistent.sink_distance =
        checked_integer<int32_t>(values[6], "sink_distance");
    persistent.previous_target_height =
        checked_integer<uint16_t>(
            values[7], "previous_target_height");
}

} // namespace product_replay_detail

inline ProductReplayTape load_product_replay_tape(
    const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error(
            "cannot open native replay tape: " + path);
    }
    std::string magic;
    std::getline(input, magic);
    if (magic != "SKYROADS_PORT_REPLAY_V1") {
        throw std::runtime_error(
            "native replay tape has an unknown format");
    }
    ProductReplayTape tape;
    product_replay_detail::require_tag(input, "target");
    input >> tape.target_sha256;
    if (tape.target_sha256 != kProductReplayTargetSha256) {
        throw std::runtime_error(
            "native replay target identity differs");
    }
    product_replay_detail::require_tag(input, "level");
    input >> tape.playable_level;
    if (tape.playable_level >= kPlayableLevelCount) {
        throw std::out_of_range(
            "native replay playable level is out of range");
    }
    product_replay_detail::require_tag(input, "config");
    unsigned adjust_jumps = 0;
    input >> tape.config.road_length
          >> tape.config.gravity
          >> tape.config.oxygen_time
          >> tape.config.fuel_distance
          >> adjust_jumps;
    if (adjust_jumps > 1u) {
        throw std::out_of_range(
            "native replay adjust-jumps flag is out of range");
    }
    tape.config.adjust_jumps = adjust_jumps != 0;
    product_replay_detail::require_tag(input, "state");
    product_replay_detail::read_state(input, tape.initial_state);
    product_replay_detail::require_tag(input, "persistent");
    product_replay_detail::read_persistent(
        input, tape.initial_persistent);
    product_replay_detail::require_tag(input, "ticks");
    std::size_t tick_count = 0;
    input >> tick_count;
    if (tick_count == 0 || tick_count > 10'000'000u) {
        throw std::out_of_range(
            "native replay tick count is invalid");
    }
    tape.ticks.reserve(tick_count);
    for (std::size_t index = 0; index < tick_count; ++index) {
        product_replay_detail::require_tag(input, "tick");
        ProductReplayTick tick;
        long long throttle = 0;
        long long steer = 0;
        unsigned jump = 0;
        unsigned exit = 0;
        input >> tick.target_frame
              >> tick.clock_before
              >> throttle
              >> steer
              >> jump
              >> exit;
        tick.input.throttle =
            product_replay_detail::checked_integer<int16_t>(
                throttle, "input.throttle");
        tick.input.steer =
            product_replay_detail::checked_integer<int16_t>(
                steer, "input.steer");
        if (jump > 1u ||
            exit > static_cast<unsigned>(
                       GameplayTickExit::RoadEnd)) {
            throw std::out_of_range(
                "native replay tick flags are out of range");
        }
        tick.input.jump = jump != 0;
        tick.expected_exit =
            static_cast<GameplayTickExit>(exit);
        product_replay_detail::read_state(
            input, tick.expected_state);
        product_replay_detail::read_persistent(
            input, tick.expected_persistent);
        tape.ticks.push_back(tick);
    }
    std::string trailing;
    if (!input || (input >> trailing)) {
        throw std::runtime_error(
            "native replay tape is truncated or has trailing data");
    }
    return tape;
}

inline bool product_replay_state_equal(
    const GameplayState& left,
    const GameplayState& right) {
    return left.position.x == right.position.x &&
        left.position.y == right.position.y &&
        left.position.z == right.position.z &&
        left.forward_velocity == right.forward_velocity &&
        left.steering_angle == right.steering_angle &&
        left.sink_velocity == right.sink_velocity &&
        left.vertical_velocity == right.vertical_velocity &&
        left.jump_velocity_adjustment ==
            right.jump_velocity_adjustment &&
        left.current_jump_adjusted ==
            right.current_jump_adjusted &&
        left.fuel == right.fuel &&
        left.oxygen == right.oxygen &&
        left.crash == right.crash &&
        left.crash_time == right.crash_time &&
        left.burning_time == right.burning_time &&
        left.vertical_acceleration ==
            right.vertical_acceleration &&
        left.clock == right.clock &&
        left.sound_started_at == right.sound_started_at;
}

inline bool product_replay_persistent_equal(
    const GameplayPersistent& left,
    const GameplayPersistent& right) {
    return left.jump_adjusted == right.jump_adjusted &&
        left.jumping == right.jumping &&
        left.jump_start_height == right.jump_start_height &&
        left.on_ground == right.on_ground &&
        left.slippery == right.slippery &&
        left.sticky == right.sticky &&
        left.sink_distance == right.sink_distance &&
        left.previous_target_height ==
            right.previous_target_height;
}

} // namespace skyroads
