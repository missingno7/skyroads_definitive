#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>

#include "process_slab.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

void check_state(const skyroads::ProcessSlabState& actual,
                 const skyroads::ProcessSlabState& expected,
                 const char* message) {
    check(actual == expected, message);
}

void check_no_sfx(const skyroads::ProcessSlabResult& result,
                  const char* message) {
    check(result.sfx_event_count == 0, message);
}

void check_one_sfx(
    const skyroads::ProcessSlabResult& result,
    skyroads::SfxEvent event,
    const skyroads::ProcessSlabState& state_at_emission,
    const char* count_message,
    const char* event_message,
    const char* state_message) {
    check(result.sfx_event_count == 1, count_message);
    if (result.sfx_event_count != 1) return;
    check(result.sfx_events[0].event == event, event_message);
    check_state(result.sfx_events[0].state_at_emission,
                state_at_emission, state_message);
}

bool is_recovered_slab(uint8_t slab) {
    return slab == skyroads::kBrakeSlab ||
           slab == skyroads::kSuppliesSlab ||
           slab == skyroads::kSpeedSlab ||
           slab == skyroads::kFireSlab;
}

void test_sfx_vocabulary_and_slab_mask() {
    check(skyroads::sfx_selector(skyroads::SfxEvent::Explosion) == 0,
          "explosion SFX must retain original selector 0");
    check(skyroads::sfx_selector(skyroads::SfxEvent::Bounce) == 1,
          "bounce SFX must retain original selector 1");
    check(skyroads::sfx_selector(skyroads::SfxEvent::Push) == 2,
          "push SFX must retain original selector 2");
    check(skyroads::sfx_selector(skyroads::SfxEvent::FuelOut) == 3,
          "fuel-out SFX must retain original selector 3");
    check(skyroads::sfx_selector(skyroads::SfxEvent::Supplies) == 4,
          "supplies SFX must retain original selector 4");

    // Disable every recovered slab's gate.  This proves that all sixteen low
    // nibbles are decoded after masking without unrelated state noise.
    const skyroads::ProcessSlabState input{
        0x1234, 7, 5, 0x1111, 0x2222};
    for (uint16_t slab = 0; slab != 16; ++slab) {
        const uint16_t raw_slab =
            static_cast<uint16_t>(0xFFF0u | slab);
        const skyroads::ProcessSlabResult result =
            skyroads::process_slab(input, raw_slab);
        check(result.slab_nibble == slab,
              "slab decoder must preserve exactly the low nibble");
        check_state(result.state, input,
                    "gated slab-mask sweep must not mutate state");
        check_no_sfx(result,
                     "gated slab-mask sweep must not emit SFX");
    }
}

void test_unknown_slabs_only_clamp() {
    for (uint16_t slab = 0; slab != 16; ++slab) {
        if (is_recovered_slab(static_cast<uint8_t>(slab))) continue;
        const skyroads::ProcessSlabState input{
            0x0100, 0, 0, 0, 0};
        const skyroads::ProcessSlabResult result =
            skyroads::process_slab(input, slab);
        check_state(result.state, input,
                    "unknown slab nibble must not mutate in-range state");
        check_no_sfx(result,
                     "unknown slab nibble must not emit SFX");
    }
}

void test_brake_speed_slabs_and_burning_gate() {
    {
        const skyroads::ProcessSlabState input{
            skyroads::kSlabSlowdown, 8, 0, 10, 20};
        const skyroads::ProcessSlabResult result =
            skyroads::process_slab(
                input, static_cast<uint16_t>(
                           0xFFF0u | skyroads::kBrakeSlab));
        skyroads::ProcessSlabState expected = input;
        expected.vx = 0;
        check_state(result.state, expected,
                    "BRAKE slab must subtract SLAB_SLOWDOWN when not burning");
        check_no_sfx(result, "BRAKE slab must not emit SFX");
    }
    {
        const skyroads::ProcessSlabState input{
            0, 8, 0, 10, 20};
        const skyroads::ProcessSlabResult result =
            skyroads::process_slab(
                input, static_cast<uint16_t>(
                           0xFFF0u | skyroads::kSpeedSlab));
        skyroads::ProcessSlabState expected = input;
        expected.vx = skyroads::kSlabSpeedup;
        check_state(result.state, expected,
                    "SPEED slab must add SLAB_SPEEDUP when not burning");
        check_no_sfx(result, "SPEED slab must not emit SFX");
    }

    for (uint16_t burning_time :
         {uint16_t{1}, uint16_t{0xFFFF}}) {
        const skyroads::ProcessSlabState input{
            0x0400, 8, burning_time, 10, 20};
        check_state(
            skyroads::process_slab(input, skyroads::kBrakeSlab).state,
            input, "nonzero burning_time must gate the BRAKE slab");
        check_state(
            skyroads::process_slab(input, skyroads::kSpeedSlab).state,
            input, "nonzero burning_time must gate the SPEED slab");
    }
}

void test_supplies_threshold_matrix_and_order() {
    constexpr uint16_t fuel_values[] = {
        static_cast<uint16_t>(
            skyroads::kSuppliesFuelSfxThreshold - 1),
        skyroads::kSuppliesFuelSfxThreshold,
        static_cast<uint16_t>(
            skyroads::kSuppliesFuelSfxThreshold + 1),
    };
    constexpr uint16_t oxy_values[] = {
        static_cast<uint16_t>(
            skyroads::kSuppliesOxySfxThreshold - 1),
        skyroads::kSuppliesOxySfxThreshold,
        static_cast<uint16_t>(
            skyroads::kSuppliesOxySfxThreshold + 1),
    };

    for (uint16_t fuel : fuel_values) {
        for (uint16_t oxy : oxy_values) {
            const skyroads::ProcessSlabState input{
                0x0200, skyroads::kNoCrash, 9, fuel, oxy};
            const skyroads::ProcessSlabResult result =
                skyroads::process_slab(input, skyroads::kSuppliesSlab);
            skyroads::ProcessSlabState expected = input;
            expected.fuel = skyroads::kMaxFuel;
            expected.oxy = skyroads::kMaxOxy;
            check_state(result.state, expected,
                        "SUPPLIES slab must refill fuel and oxy");

            const bool emits =
                fuel < skyroads::kSuppliesFuelSfxThreshold ||
                oxy < skyroads::kSuppliesOxySfxThreshold;
            if (emits) {
                check_one_sfx(
                    result, skyroads::SfxEvent::Supplies, input,
                    "low resources must emit exactly one SFX",
                    "low resources must emit supplies SFX",
                    "SUPPLIES SFX must precede both resource refills");
            } else {
                check_no_sfx(
                    result,
                    "resources at or above both thresholds must not emit SFX");
            }
        }
    }

    for (uint16_t crash_type :
         {uint16_t{1}, uint16_t{2}, uint16_t{0xFFFF}}) {
        const skyroads::ProcessSlabState input{
            0x0200, crash_type, 9, 0, 0};
        const skyroads::ProcessSlabResult result =
            skyroads::process_slab(input, skyroads::kSuppliesSlab);
        check_state(result.state, input,
                    "nonzero crash_type must gate SUPPLIES refills");
        check_no_sfx(result,
                     "nonzero crash_type must gate SUPPLIES SFX");
    }
}

void test_fire_slab_matrix_and_order() {
    constexpr uint16_t crash_types[] = {0, 1, 2, 0xFFFF};
    constexpr uint16_t burning_times[] = {0, 1, 0xFFFF};

    for (uint16_t crash_type : crash_types) {
        for (uint16_t burning_time : burning_times) {
            const skyroads::ProcessSlabState input{
                0x0200, crash_type, burning_time, 11, 22};
            const skyroads::ProcessSlabResult result =
                skyroads::process_slab(input, skyroads::kFireSlab);
            skyroads::ProcessSlabState expected = input;
            if (expected.crash_type == skyroads::kNoCrash) {
                expected.crash_type = skyroads::kExplosionCrash;
            }
            if (expected.burning_time == 0) expected.burning_time = 1;
            check_state(
                result.state, expected,
                "FIRE slab must apply its independent crash and burn gates");

            if (burning_time == 0) {
                check_one_sfx(
                    result, skyroads::SfxEvent::Explosion, expected,
                    "zero burning_time must emit exactly one FIRE SFX",
                    "FIRE slab must emit explosion SFX",
                    "FIRE SFX must follow crash_type and burning_time writes");
            } else {
                check_no_sfx(
                    result,
                    "nonzero burning_time must suppress FIRE SFX");
            }
        }
    }
}

void test_signed_clamp_and_wrapped_extremes() {
    struct ClampCase {
        int32_t input;
        int32_t expected;
    };
    constexpr ClampCase clamp_cases[] = {
        {std::numeric_limits<int32_t>::min(), 0},
        {-1, 0},
        {0, 0},
        {1, 1},
        {skyroads::kMaximumSpeed, skyroads::kMaximumSpeed},
        {skyroads::kMaximumSpeed + 1, skyroads::kMaximumSpeed},
        {std::numeric_limits<int32_t>::max(), skyroads::kMaximumSpeed},
    };
    for (const ClampCase& expected : clamp_cases) {
        const skyroads::ProcessSlabState input{
            expected.input, 7, 7, 11, 22};
        const skyroads::ProcessSlabResult result =
            skyroads::process_slab(input, 0);
        check(result.state.vx == expected.expected,
              "common tail must perform the recovered signed vx clamp");
    }

    struct WrappedCase {
        uint8_t slab;
        int32_t input;
        int32_t expected;
    };
    constexpr WrappedCase wrapped_cases[] = {
        {skyroads::kSpeedSlab,
         std::numeric_limits<int32_t>::max(), 0},
        {skyroads::kSpeedSlab,
         std::numeric_limits<int32_t>::max() - 302, 0},
        {skyroads::kSpeedSlab,
         std::numeric_limits<int32_t>::max() - 303,
         skyroads::kMaximumSpeed},
        {skyroads::kBrakeSlab,
         std::numeric_limits<int32_t>::min(),
         skyroads::kMaximumSpeed},
        {skyroads::kBrakeSlab,
         std::numeric_limits<int32_t>::min() + 302,
         skyroads::kMaximumSpeed},
        {skyroads::kBrakeSlab,
         std::numeric_limits<int32_t>::min() + 303, 0},
    };
    for (const WrappedCase& expected : wrapped_cases) {
        const skyroads::ProcessSlabState input{
            expected.input, 7, 0, 11, 22};
        const skyroads::ProcessSlabResult result =
            skyroads::process_slab(input, expected.slab);
        check(result.state.vx == expected.expected,
              "slab speed step must wrap as 32-bit words before clamping");
    }
}

void test_sfx_precedes_common_clamp() {
    {
        const skyroads::ProcessSlabState input{
            skyroads::kMaximumSpeed + 1, skyroads::kNoCrash, 8, 0,
            skyroads::kSuppliesOxySfxThreshold};
        const skyroads::ProcessSlabResult result =
            skyroads::process_slab(input, skyroads::kSuppliesSlab);
        check(result.state.vx == skyroads::kMaximumSpeed,
              "SUPPLIES final state must include the common upper clamp");
        check_one_sfx(
            result, skyroads::SfxEvent::Supplies, input,
            "SUPPLIES clamp fixture must emit exactly one SFX",
            "SUPPLIES clamp fixture must emit supplies SFX",
            "SUPPLIES snapshot must precede refills and common clamp");
    }
    {
        const skyroads::ProcessSlabState input{
            -1, skyroads::kNoCrash, 0, 11, 22};
        const skyroads::ProcessSlabResult result =
            skyroads::process_slab(input, skyroads::kFireSlab);
        skyroads::ProcessSlabState at_sfx = input;
        at_sfx.crash_type = skyroads::kExplosionCrash;
        at_sfx.burning_time = 1;
        check(result.state.vx == 0,
              "FIRE final state must include the common lower clamp");
        check_one_sfx(
            result, skyroads::SfxEvent::Explosion, at_sfx,
            "FIRE clamp fixture must emit exactly one SFX",
            "FIRE clamp fixture must emit explosion SFX",
            "FIRE snapshot must follow state writes but precede clamp");
    }
}

} // namespace

int main() {
    test_sfx_vocabulary_and_slab_mask();
    test_unknown_slabs_only_clamp();
    test_brake_speed_slabs_and_burning_gate();
    test_supplies_threshold_matrix_and_order();
    test_fire_slab_matrix_and_order();
    test_signed_clamp_and_wrapped_extremes();
    test_sfx_precedes_common_clamp();

    if (failures != 0) {
        std::cerr << failures << " process_slab 1B49 test(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "process_slab 1010:1B49: PASS\n";
    return EXIT_SUCCESS;
}
