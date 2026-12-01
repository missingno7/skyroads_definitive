#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <vector>

#include "change_coordinates.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

void check_position(
    const skyroads::Coordinates& actual,
    const skyroads::Coordinates& expected,
    const char* message) {
    if (actual == expected) return;
    std::cerr << "FAIL: " << message
              << " actual=(" << actual.x << ',' << actual.y << ','
              << actual.z << ") expected=(" << expected.x << ','
              << expected.y << ',' << expected.z << ")\n";
    ++failures;
}

void test_integer_helpers_exhaustive() {
    for (uint32_t delta = 0; delta != 0x10000u; ++delta) {
        for (uint16_t index = 1;
             index <= skyroads::kChangeCoordinatesSweepSteps; ++index) {
            const uint16_t product = static_cast<uint16_t>(delta * index);
            const int32_t signed_product = product < 0x8000u
                ? static_cast<int32_t>(product)
                : static_cast<int32_t>(product) - 0x10000;
            const uint16_t expected =
                static_cast<uint16_t>(
                    signed_product /
                    skyroads::kChangeCoordinatesSweepDivisor);
            check(
                skyroads::change_coordinates_interpolate16(
                    static_cast<uint16_t>(0xA55Au + delta),
                    0xA55A, index) == expected,
                "16-bit interpolation must match wrapped IMUL/CWD/IDIV");
        }
        check(
            skyroads::change_coordinates_wrapped_abs16(
                static_cast<uint16_t>(delta)) ==
                static_cast<uint16_t>(
                    delta < 0x8000u ? delta : 0x10000u - delta),
            "wrapped signed-word magnitude must match every bit pattern");
    }

    check(
        skyroads::change_coordinates_mul32(0xFFFFFFFFu, 5) ==
            0xFFFFFFFBu,
        "32-bit multiply must retain the wrapped low dword");
    check(
        skyroads::change_coordinates_signed_div32(0x80000000u, 5) ==
            0xE6666667u,
        "signed dword division must truncate INT32_MIN/5 toward zero");
    check(
        skyroads::change_coordinates_interpolate_x(
            0x00000020u, 0xFFFFFFF0u, 1) == 9,
        "x interpolation must accept a wrapped positive delta");
    check(
        skyroads::change_coordinates_interpolate_x(
            0x00000020u, 0xFFFFFFF0u, 5) == 0x30,
        "fifth x interpolation must reach the wrapped endpoint delta");
}

void test_already_at_target() {
    const skyroads::Coordinates position{
        0x12345678u, 0x8000, 0x2800};
    unsigned probes = 0;
    const auto result = skyroads::change_coordinates(
        {position, position},
        [&](const skyroads::Coordinates&) {
            ++probes;
            return true;
        });
    check(
        result.exit == skyroads::ChangeCoordinatesExit::AlreadyAtTarget,
        "equal target must take the cache-hit early exit");
    check_position(
        result.position, position,
        "equal target must preserve all authoritative coordinates");
    check(
        probes == 0 && result.total_probe_count == 0,
        "equal target must not invoke the collision predicate");
}

void test_all_sweep_samples_safe() {
    const skyroads::ChangeCoordinatesInput input{
        {1000, 0x8000, 0x2800},
        {1500, 0x8100, 0x2900},
    };
    std::vector<skyroads::Coordinates> probes;
    const auto result = skyroads::change_coordinates(
        input,
        [&](const skyroads::Coordinates& position) {
            probes.push_back(position);
            return false;
        });

    check_position(
        result.position, input.target,
        "five safe sweep samples must commit the exact target");
    check(
        !result.sweep_blocked &&
            result.first_blocked_sweep_index == 6 &&
            result.committed_sweep_index == 5,
        "all-safe sweep must retain the original SI=6/K=5 boundary");
    check(
        result.sweep_probe_count == 5 &&
            result.x_probe_count == 0 &&
            result.y_probe_count == 0 &&
            result.z_probe_count == 0,
        "all-safe sweep must need no refinement probes");
    check(
        probes.size() == 5 &&
            probes.front() ==
                skyroads::Coordinates{1100, 0x8033, 0x2833} &&
            probes.back() == input.target,
        "sweep interpolation sequence must use exact fifths");
}

void test_every_candidate_blocked() {
    const skyroads::ChangeCoordinatesInput input{
        {1000, 0x8000, 0x2800},
        {1500, 0x8100, 0x2900},
    };
    std::vector<skyroads::Coordinates> probes;
    const auto result = skyroads::change_coordinates(
        input,
        [&](const skyroads::Coordinates& position) {
            probes.push_back(position);
            return true;
        });

    check_position(
        result.position, input.current,
        "an always-blocked move must preserve the starting position");
    check(
        result.sweep_blocked &&
            result.first_blocked_sweep_index == 1 &&
            result.committed_sweep_index == 0,
        "first blocked sweep sample must commit interpolation index zero");
    check(
        result.sweep_probe_count == 1 &&
            result.x_probe_count == 3 &&
            result.y_probe_count == 4 &&
            result.z_probe_count == 4 &&
            result.total_probe_count == 12,
        "blocked refinement must test every applicable step magnitude once");
    check(
        probes.size() == 12 &&
            probes[1].x == 1256 &&
            probes[4].y == 0x807D &&
            probes[8].z == 0x287D,
        "blocked phase probes must occur in x/y/z order");
}

void test_first_block_then_refine_to_target() {
    const skyroads::ChangeCoordinatesInput input{
        {1000, 0x8000, 0x2800},
        {1500, 0x8100, 0x2900},
    };
    unsigned calls = 0;
    const auto result = skyroads::change_coordinates(
        input,
        [&](const skyroads::Coordinates&) {
            return calls++ == 0;
        });

    check_position(
        result.position, input.target,
        "safe refinement after a blocked sweep must reach the target");
    check(
        result.sweep_probe_count == 1 &&
            result.x_probe_count == 20 &&
            result.y_probe_count == 4 &&
            result.z_probe_count == 4 &&
            result.total_probe_count == 29,
        "accepted refinement loops must retain exact probe counts");
}

void test_contact_wall_and_axis_order() {
    const skyroads::ChangeCoordinatesInput input{
        {1000, 0x8000, 0x2800},
        {1500, 0x8100, 0x2900},
    };
    std::vector<skyroads::Coordinates> probes;
    const auto result = skyroads::change_coordinates(
        input,
        [&](const skyroads::Coordinates& position) {
            probes.push_back(position);
            return position.x >= 1250;
        });

    check_position(
        result.position, {1249, 0x8100, 0x2900},
        "x contact must stop one unit before the wall, then refine axes");
    check(
        result.sweep_probe_count == 3 &&
            result.x_probe_count == 7 &&
            result.y_probe_count == 6 &&
            result.z_probe_count == 6,
        "contact fixture must exercise accepted and blocked inner loops");
    check(
        probes[0].x == 1100 &&
            probes[1].x == 1200 &&
            probes[2].x == 1300 &&
            probes[3].x == 1456 &&
            probes[9].x == 1250 &&
            probes[10].y != probes[9].y,
        "contact probes must preserve sweep/x/y ordering");
}

void test_negative_axis_direction_and_unsigned_seam() {
    {
        const skyroads::ChangeCoordinatesInput input{
            {1000, 0x8100, 0x2800},
            {1000, 0x8000, 0x2800},
        };
        std::vector<skyroads::Coordinates> probes;
        unsigned calls = 0;
        const auto result = skyroads::change_coordinates(
            input,
            [&](const skyroads::Coordinates& position) {
                probes.push_back(position);
                return calls++ == 0;
            });
        check_position(
            result.position, input.target,
            "negative y refinement must reach its target");
        check(
            probes.size() == 5 && probes[1].y == 0x8083,
            "negative y refinement must begin with minus 125");
    }

    {
        const skyroads::ChangeCoordinatesInput input{
            {1000, 0xFF00, 0x2800},
            {1000, 0x0100, 0x2800},
        };
        std::vector<skyroads::Coordinates> probes;
        const auto result = skyroads::change_coordinates(
            input,
            [&](const skyroads::Coordinates& position) {
                probes.push_back(position);
                return true;
            });
        check_position(
            result.position, input.current,
            "blocked unsigned-seam refinement must preserve current state");
        check(
            probes.size() == 5 &&
                probes.front().y == 0xFF66 &&
                probes[1].y == 0xFE83,
            "axis direction must use unsigned target/current comparison");
    }
}

void test_minimum_signed_axis_delta_stops() {
    const skyroads::ChangeCoordinatesInput input{
        {1000, 0x8000, 0x2800},
        {1000, 0x0000, 0x2800},
    };
    std::vector<skyroads::Coordinates> probes;
    const auto result = skyroads::change_coordinates(
        input,
        [&](const skyroads::Coordinates& position) {
            probes.push_back(position);
            return true;
        });
    check_position(
        result.position, input.current,
        "axis delta -32768 must preserve current state after blocked sweep");
    check(
        result.sweep_probe_count == 1 &&
            result.y_probe_count == 0 &&
            result.total_probe_count == 1,
        "wrapped abs(0x8000) must fail the original signed JGE refinement");
}

void test_x_wrap() {
    const skyroads::ChangeCoordinatesInput input{
        {0xFFFFFFF0u, 0x8000, 0x2800},
        {0x00000020u, 0x8000, 0x2800},
    };
    std::vector<skyroads::Coordinates> probes;
    const auto result = skyroads::change_coordinates(
        input,
        [&](const skyroads::Coordinates& position) {
            probes.push_back(position);
            return false;
        });
    check_position(
        result.position, input.target,
        "wrapped forward sweep must reach the low-dword endpoint");
    check(
        probes.size() == 5 &&
            probes.front().x == 0xFFFFFFF9u &&
            probes.back().x == 0x00000020u,
        "wrapped x interpolation must match original modulo arithmetic");
}

void test_direct_collision_composition() {
    const skyroads::ChangeCoordinatesInput input{
        {0, 0x8000, 0x2800},
        {500, 0x8100, 0x2900},
    };
    unsigned road_reads = 0;
    unsigned max_tunnel_z_reads = 0;
    unsigned min_tunnel_z_reads = 0;
    const auto result = skyroads::change_coordinates_with_road(
        input,
        [&](const skyroads::RoadCellResult&) {
            ++road_reads;
            return uint16_t{0};
        },
        [&](uint16_t) {
            ++max_tunnel_z_reads;
            return uint16_t{0};
        },
        [&](uint16_t) {
            ++min_tunnel_z_reads;
            return uint16_t{0};
        });

    check_position(
        result.position, input.target,
        "direct 186B->1732 composition must accept an empty road");
    check(
        result.total_probe_count == 5 && road_reads == 10,
        "each empty-road coordinate probe must make two typed road-cell reads");
    check(
        max_tunnel_z_reads == 0 && min_tunnel_z_reads == 0,
        "no-building collision exits must avoid tunnel-bound reads");
}

} // namespace

int main() {
    test_integer_helpers_exhaustive();
    test_already_at_target();
    test_all_sweep_samples_safe();
    test_every_candidate_blocked();
    test_first_block_then_refine_to_target();
    test_contact_wall_and_axis_order();
    test_negative_axis_direction_and_unsigned_seam();
    test_minimum_signed_axis_delta_stops();
    test_x_wrap();
    test_direct_collision_composition();

    if (failures != 0) {
        std::cerr << failures << " change_coordinates test(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "change_coordinates 1010:186B: PASS\n";
    return EXIT_SUCCESS;
}
