#include <cstdint>
#include <iostream>
#include <limits>

#include "jump_planning.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

uint16_t row_from_road(const skyroads::RoadCellResult& road) {
    return static_cast<uint16_t>(
        (road.offset - skyroads::kRoadTableBase) /
        skyroads::kRoadRowBytes);
}

void test_slab_bad_decoding() {
    int reads = 0;
    auto empty_reader = [&](const skyroads::RoadCellResult&) {
        ++reads;
        return uint16_t{0};
    };

    const auto out_of_range =
        skyroads::slab_bad(0, 0, empty_reader);
    check(out_of_range.bad, "out-of-range road must be empty and bad");
    check(reads == 0, "out-of-range road must not read the road table");

    auto tunnel_reader = [](const skyroads::RoadCellResult&) {
        return uint16_t{0x0100};
    };
    const auto tunnel =
        skyroads::slab_bad(0, 0x8000, tunnel_reader);
    check(!tunnel.bad, "tunnel type must be accepted");
    check(tunnel.reason == skyroads::SlabBadReason::Tunnel,
          "tunnel must retain its dedicated exit");

    auto fire_reader = [](const skyroads::RoadCellResult&) {
        return uint16_t{0x000C};
    };
    const auto fire = skyroads::slab_bad(0, 0x8000, fire_reader);
    check(fire.bad, "fire slab must be rejected");
    check(fire.reason == skyroads::SlabBadReason::Fire,
          "fire must retain its dedicated reason");

    auto building_reader = [](const skyroads::RoadCellResult&) {
        return uint16_t{0x0320};
    };
    const auto building =
        skyroads::slab_bad(0, 0x8000, building_reader);
    check(!building.bad,
          "non-tunnel typed slab must decode its shifted slab nibble");
    check(building.slab_type == 0x0300 && building.slab_value == 2,
          "typed slab decoding must use the target's shift-before-mask");
}

void test_simulate_jump_paths() {
    const skyroads::JumpEnvironment still{};
    const skyroads::JumpKinematics one_step{
        0, 0x8000, 0x2801, 0, 0, -2};

    int reads = 0;
    auto safe_reader = [&](const skyroads::RoadCellResult&) {
        ++reads;
        return uint16_t{1};
    };
    const auto safe =
        skyroads::simulate_jump(one_step, still, safe_reader);
    check(safe.successful, "solid takeoff and landing must be safe");
    check(safe.steps == 1, "descending one-step jump must take one step");
    check(safe.state.z == 0x27FF,
          "vertical position must use wrapped word addition");
    check(reads == 2, "safe landing must probe both endpoint slabs");

    reads = 0;
    auto bad_first_reader = [&](const skyroads::RoadCellResult&) {
        ++reads;
        return uint16_t{0};
    };
    const auto bad_first =
        skyroads::simulate_jump(one_step, still, bad_first_reader);
    check(!bad_first.successful &&
              bad_first.exit ==
                  skyroads::SimulateJumpExit::PreviousSlabBad,
          "bad takeoff endpoint must reject the jump");
    check(reads == 1,
          "bad first endpoint must short-circuit the landing probe");

    reads = 0;
    auto bad_landing_reader = [&](const skyroads::RoadCellResult&) {
        ++reads;
        return static_cast<uint16_t>(reads == 1 ? 1 : 0);
    };
    const auto bad_landing =
        skyroads::simulate_jump(one_step, still, bad_landing_reader);
    check(!bad_landing.successful &&
              bad_landing.exit ==
                  skyroads::SimulateJumpExit::LandingSlabBad,
          "bad landing endpoint must reject after a safe previous endpoint");
    check(reads == 2,
          "landing rejection must retain the ordered two-probe path");

    skyroads::JumpKinematics left = one_step;
    left.y = skyroads::kJumpLeftBorder;
    left.ay = -1;
    const auto boundary =
        skyroads::simulate_jump(left, still, safe_reader);
    check(!boundary.successful &&
              boundary.exit == skyroads::SimulateJumpExit::LeftBoundary,
          "unsigned lateral bound must reject a step below the left edge");

    skyroads::JumpKinematics right = one_step;
    right.y = skyroads::kJumpRightBorder;
    right.ay = 1;
    const auto right_boundary =
        skyroads::simulate_jump(right, still, safe_reader);
    check(!right_boundary.successful &&
              right_boundary.exit ==
                  skyroads::SimulateJumpExit::RightBoundary,
          "unsigned lateral bound must reject a step above the right edge");

    skyroads::JumpKinematics accelerate = one_step;
    accelerate.vx = skyroads::kJumpMaximumVx - 10;
    const skyroads::JumpEnvironment thrust{0, 0, 1};
    const auto clamped =
        skyroads::simulate_jump(accelerate, thrust, safe_reader);
    check(clamped.state.vx == skyroads::kJumpMaximumVx,
          "vertical control must clamp simulated forward speed");

    skyroads::JumpKinematics high_word = one_step;
    high_word.vx = 0x00010000;
    const auto high_clamped =
        skyroads::simulate_jump(high_word, still, safe_reader);
    check(high_clamped.state.vx == skyroads::kJumpMaximumVx,
          "positive high-word speed must take the upper clamp");

    skyroads::JumpKinematics negative = one_step;
    negative.vx = -1;
    const auto low_clamped =
        skyroads::simulate_jump(negative, still, safe_reader);
    check(low_clamped.state.vx == 0,
          "negative speed must take the lower clamp");
}

void test_adjust_jump_selection_and_failure() {
    const skyroads::JumpEnvironment still{};
    skyroads::AdjustJumpState input;
    input.jump = {
        0x0000F100u, 0x8000, 0x2801, 0x1000, 0, -2};
    input.vx_adjust = 77;
    input.current_jump_adjusted = 9;

    auto row_zero_only = [](const skyroads::RoadCellResult& road) {
        return static_cast<uint16_t>(
            row_from_road(road) == 0 ? 1 : 0);
    };
    const auto adjusted =
        skyroads::adjust_jump(input, still, row_zero_only);
    check(adjusted.found_safe_jump,
          "speed decrease must find the engineered row-zero landing");
    check(adjusted.adjustment ==
              skyroads::JumpAdjustment::SpeedDecrease,
          "adjuster must try the target's four strategies in order");
    check(adjusted.adjustment_tenths == 1,
          "first speed-decrease trial must retain adjustment index one");
    check(adjusted.simulation_count == 5,
          "initial, two lateral, speed-up, and speed-down simulations expected");
    check(adjusted.state.jump.vx == 0x0E67,
          "ten-percent speed decrease must truncate toward zero");
    check(adjusted.state.vx_adjust == -0x0199,
          "vx_adjust must be selected vx minus original vx");
    check(adjusted.state.current_jump_adjusted == 1,
          "successful correction must set current_jump_adjusted");

    auto always_bad = [](const skyroads::RoadCellResult&) {
        return uint16_t{0};
    };
    input.vx_adjust = 123;
    input.current_jump_adjusted = 7;
    const auto failed =
        skyroads::adjust_jump(input, still, always_bad);
    check(!failed.found_safe_jump,
          "all-empty road must exhaust the adjustment search");
    check(failed.simulation_count == skyroads::kMaximumJumpSimulations,
          "full search must execute all 25 simulations");
    check(failed.adjustment_tenths == 7,
          "exhausted loop must retain the post-loop index");
    check(failed.state.jump.vx == input.jump.vx &&
              failed.state.jump.ay == input.jump.ay,
          "failed search must restore vx and ay");
    check(failed.state.vx_adjust == 0,
          "failed search must publish zero vx adjustment");
    check(failed.state.current_jump_adjusted == 7,
          "failed search must preserve the existing adjustment latch");

    auto always_safe = [](const skyroads::RoadCellResult&) {
        return uint16_t{1};
    };
    const auto original =
        skyroads::adjust_jump(input, still, always_safe);
    check(original.found_safe_jump &&
              original.adjustment == skyroads::JumpAdjustment::Original,
          "safe original trajectory must return immediately");
    check(original.simulation_count == 1,
          "safe original trajectory must run only one simulation");
    check(original.state.vx_adjust == input.vx_adjust &&
              original.state.current_jump_adjusted ==
                  input.current_jump_adjusted,
          "early success must not touch adjustment outputs");
}

void test_adjustment_fraction_wrap_order() {
    check(
        skyroads::jump_detail::lateral_fraction_tenths(30000, 2) ==
            -553,
        "lateral trial must wrap the IMUL result to AX before IDIV 10");
    check(
        skyroads::jump_detail::speed_fraction_tenths(
            std::numeric_limits<int32_t>::max(), 2) == 0,
        "speed trial must wrap the dword product before signed division");
}

} // namespace

int main() {
    test_slab_bad_decoding();
    test_simulate_jump_paths();
    test_adjust_jump_selection_and_failure();
    test_adjustment_fraction_wrap_order();
    if (failures != 0) {
        std::cerr << failures << " jump-planning test(s) failed\n";
        return 1;
    }
    std::cout << "PASS jump-planning detached semantics\n";
    return 0;
}
