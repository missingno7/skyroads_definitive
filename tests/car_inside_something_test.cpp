#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "car_inside_something.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

skyroads::CarInsideBuildingResult evaluate_building(
    const skyroads::CarInsideBuildingInput& input,
    const skyroads::CarInsideBuildingBounds& bounds,
    std::vector<char>& reads) {
    return skyroads::car_inside_building(
        input,
        [&](uint16_t deviation) {
            check(deviation == input.y_deviation,
                  "max_tunnel_z reader must receive the selected deviation");
            reads.push_back('L');
            return bounds.max_tunnel_z;
        },
        [&](uint16_t deviation) {
            check(deviation == input.y_deviation,
                  "min_tunnel_z reader must receive the selected deviation");
            reads.push_back('H');
            return bounds.min_tunnel_z;
        });
}

void test_car_inside_building_arms_and_lazy_reads() {
    using Arm = skyroads::CarInsideBuildingArm;
    const skyroads::CarInsideBuildingBounds bounds{8, 16};
    std::vector<char> reads;

    auto result = evaluate_building({0x0100, 38, 0x2800}, bounds, reads);
    check(result.arm == Arm::DeviationOutOfRange,
          "deviation 38 must take the unsigned cull arm");
    check(result.value == 0 && reads.empty(),
          "culled deviation must return zero without bound reads");
    check(result.compare_lhs == 38 && result.compare_rhs == 37,
          "culled deviation must expose the limiting comparison");

    reads.clear();
    result = evaluate_building({0x0600, 3, 0x2800}, bounds, reads);
    check(result.arm == Arm::DefaultType,
          "unknown slab type 0x600 must take the default arm");
    check(result.value == 0x0600 && reads.empty(),
          "default arm must return the masked slab type, not a bool");
    check(result.compare_lhs == 0x0600 &&
              result.compare_rhs == 0x0500,
          "default arm must retain the final slab-type comparison");

    reads.clear();
    result = evaluate_building({0x0200, 3, 0x31FF}, bounds, reads);
    check(result.arm == Arm::Wall && result.value == 1,
          "wall slab must accept z=0x31FF");
    check(reads.empty() && !result.bx_written,
          "wall slab must not read bounds or derive BX");
    reads.clear();
    result = evaluate_building({0x0200, 3, 0x3200}, bounds, reads);
    check(result.value == 0,
          "wall slab threshold equality must reject");

    reads.clear();
    result = evaluate_building({0x0400, 3, 0x3BFF}, bounds, reads);
    check(result.arm == Arm::DoubleWall && result.value == 1,
          "double-wall slab must accept z=0x3BFF");
    reads.clear();
    result = evaluate_building({0x0400, 3, 0x3C00}, bounds, reads);
    check(result.value == 0,
          "double-wall slab threshold equality must reject");

    reads.clear();
    result = evaluate_building({0x0300, 3, 0x3200}, bounds, reads);
    check(result.arm == Arm::Arch && result.value == 0,
          "arch slab must reject at its threshold");
    check(reads.empty() && !result.second_test,
          "arch slab short exit must avoid the max_tunnel_z read");
    reads.clear();
    result = evaluate_building({0x0300, 3, 0x2800}, bounds, reads);
    check(result.value == 1 && reads == std::vector<char>{'L'},
          "arch slab long arm must read max_tunnel_z once and accept relative_z 12");
    check(result.second_test && result.bx_written && result.bx == 6,
          "arch slab long arm must expose its second test and deviation*2");
    reads.clear();
    result = evaluate_building({0x0300, 3, 0x2200}, bounds, reads);
    check(result.value == 0 && reads == std::vector<char>{'L'},
          "arch slab max_tunnel_z failure must still read max_tunnel_z once");

    reads.clear();
    result = evaluate_building({0x0500, 3, 0x3C00}, bounds, reads);
    check(result.arm == Arm::DoubleArch && result.value == 0,
          "double-arch slab must reject at its threshold");
    check(reads.empty() && !result.second_test,
          "double-arch slab short exit must avoid the max_tunnel_z read");
    reads.clear();
    result = evaluate_building({0x0500, 3, 0x2800}, bounds, reads);
    check(result.value == 1 && reads == std::vector<char>{'L'},
          "double-arch slab long arm must read max_tunnel_z once");

    reads.clear();
    result = evaluate_building({0x0100, 3, 0x2A00}, bounds, reads);
    check(result.arm == Arm::Tunnel && result.value == 0,
          "tunnel slab must reject when relative_z equals min_tunnel_z");
    check(reads == std::vector<char>{'H'} && !result.second_test,
          "tunnel slab min_tunnel_z rejection must not read max_tunnel_z");
    check(result.bx_written && result.bx == 6,
          "tunnel slab must derive deviation*2 before its min_tunnel_z read");
    reads.clear();
    result = evaluate_building({0x0100, 3, 0x2800}, bounds, reads);
    check(result.value == 1 &&
              reads == std::vector<char>({'H', 'L'}),
          "tunnel slab band acceptance must read min_tunnel_z then low");
    check(result.second_test,
          "tunnel slab band acceptance must expose its second test");
    reads.clear();
    result = evaluate_building({0x0100, 3, 0x2200}, bounds, reads);
    check(result.value == 0 &&
              reads == std::vector<char>({'H', 'L'}),
          "tunnel slab max_tunnel_z failure must preserve min_tunnel_z-then-max_tunnel_z order");
}

void test_deviation_arithmetic_exhaustive() {
    unsigned negative = 0;
    unsigned zero = 0;
    unsigned ordinary = 0;
    for (uint32_t y = 0; y != 0x10000u; ++y) {
        const auto deviation =
            skyroads::car_inside_something_deviation(
                static_cast<uint16_t>(y));
        check(deviation.value >= 1 && deviation.value <= 23,
              "mirrored car-inside-something collision deviation must stay in 1..23");
        check(deviation.adjacent >= 24 && deviation.adjacent <= 46,
              "adjacent collision deviation must stay in 24..46");
        if (deviation.mirror ==
            skyroads::CarInsideSomethingDeviationMirror::Negative) {
            ++negative;
            check(deviation.y_delta ==
                      skyroads::kCarInsideSomethingPositiveYDelta,
                  "negative deviation route must select positive y delta");
        } else if (deviation.mirror ==
                   skyroads::CarInsideSomethingDeviationMirror::Zero) {
            ++zero;
            check(deviation.y_delta ==
                      skyroads::kCarInsideSomethingPositiveYDelta,
                  "zero deviation route must select positive y delta");
        } else {
            ++ordinary;
            check(deviation.y_delta ==
                      skyroads::kCarInsideSomethingNegativeYDelta,
                  "ordinary deviation route must select negative y delta");
        }
    }
    check(negative != 0 && zero != 0 && ordinary != 0,
          "exhaustive y domain must exercise all mirror routes");
}

struct CarInsideSomethingFixture {
    std::vector<uint16_t> words;
    std::size_t next_word = 0;
    std::vector<uint16_t> road_offsets;
    std::vector<char> bound_reads;
    skyroads::CarInsideBuildingBounds bounds{8, 16};

    explicit CarInsideSomethingFixture(
        std::initializer_list<uint16_t> scripted_words)
        : words(scripted_words) {}

    skyroads::CarInsideSomethingResult run(
        const skyroads::CarInsideSomethingInput& input) {
        return skyroads::car_inside_something(
            input,
            [&](const skyroads::RoadCellResult& road) {
                road_offsets.push_back(road.offset);
                check(next_word < words.size(),
                      "road-word script exhausted");
                if (next_word >= words.size()) return uint16_t{0};
                return words[next_word++];
            },
            [&](uint16_t) {
                bound_reads.push_back('L');
                return bounds.max_tunnel_z;
            },
            [&](uint16_t) {
                bound_reads.push_back('H');
                return bounds.min_tunnel_z;
            });
    }
};

void test_car_inside_something_control_flow() {
    using Exit = skyroads::CarInsideSomethingExit;
    using Source = skyroads::CarInsideSomethingSlabSource;
    const skyroads::CarInsideSomethingInput base{0, 0, 0x8000, 0x2800};

    CarInsideSomethingFixture early{{0x0001, 0x0000}};
    auto result = early.run({0, 0, 0x8000, 0x2000});
    check(result.inside && result.exit == Exit::InsideSlab,
          "right slab low nibble and high-enough early edge must return inside");
    check(result.slab_source == Source::Right,
          "early path must retain its right-slab source");
    check(result.slab_probe_count == 2 &&
              result.building_probe_count == 0,
          "early path must stop after the two mandatory road probes");
    check(result.compare_lhs == 0x2600 &&
              result.compare_rhs == 0x2480,
          "early path must expose the strict edge comparison");

    CarInsideSomethingFixture equality{{0x0001, 0x0000}};
    result = equality.run({0, 0, 0x8000, 0x1E80});
    check(!result.inside && result.exit == Exit::BelowBuildingBand,
          "early-edge equality must fall through to the below-band exit");
    check(result.slab_top == 0x2480 && result.car_top == 0x2500,
          "equality fixture must exercise both recovered thresholds");

    CarInsideSomethingFixture no_kind{{0x0000, 0x0000}};
    result = no_kind.run(base);
    check(!result.inside && result.exit == Exit::NoBuildingType,
          "zero high nibbles must reject before center probing");
    check(result.compare_lhs == 0 && result.compare_rhs == 0,
          "no-kind exit must retain the right building type zero comparison");

    CarInsideSomethingFixture center_building{{0x0100, 0x0000, 0x0200}};
    result = center_building.run(base);
    check(result.inside && result.exit == Exit::InsideCenterBuilding,
          "wall slab center probe must accept z=0x2800");
    check(result.building_source == Source::Right,
          "right slab building type must authorize center probing");
    check(result.slab_probe_count == 3 &&
              result.building_probe_count == 1,
          "center-building success must avoid the adjacent slab probe");
    check(result.center_building_input.slab == 0x0200 &&
              result.center_building_input.z == 0x2800,
          "center building child call must receive center word and original z");

    CarInsideSomethingFixture left_source{{0x0000, 0x0101, 0x0200}};
    result = left_source.run(base);
    check(result.slab_source == Source::Left &&
              result.building_source == Source::Left,
          "left slab must independently supply low and high nibbles");

    CarInsideSomethingFixture adjacent_building{{
        0x0100, 0x0000, 0x0200, 0x0400}};
    result = adjacent_building.run({0, 0, 0x7480, 0x3200});
    check(result.inside && result.exit == Exit::InsideAdjacentBuilding,
          "second double-wall slab probe must accept z=0x3200");
    check(result.slab_probe_count == 4 &&
              result.building_probe_count == 2,
          "adjacent-building path must make the complete child-call sequence");
    check(result.center_building.value == 0 &&
              result.adjacent_building.value == 1,
          "adjacent-building fixture must fail first and accept second");
    check(result.adjacent_building_input.y_deviation ==
              result.deviation.adjacent,
          "adjacent building child call must use the mirrored adjacent deviation");

    CarInsideSomethingFixture none{{
        0x0100, 0x0000, 0x0200, 0x0400}};
    result = none.run({0, 0, 0x7480, 0x3C00});
    check(!result.inside && result.exit == Exit::Clear,
          "both child predicates rejecting must return not inside");
    check(result.compare_lhs == 0 && result.compare_rhs == 0,
          "final false exit must retain the adjacent building child zero comparison");

    CarInsideSomethingFixture ordered_bounds{{0x0100, 0x0000, 0x0100}};
    result = ordered_bounds.run(base);
    check(result.inside && result.exit == Exit::InsideCenterBuilding,
          "tunnel slab band fixture must accept");
    check(ordered_bounds.bound_reads ==
              std::vector<char>({'H', 'L'}),
          "parent composition must preserve child min_tunnel_z-then-max_tunnel_z reads");

    unsigned road_reads = 0;
    result = skyroads::car_inside_something(
        {0, 0, 0, 0},
        [&](const skyroads::RoadCellResult&) {
            ++road_reads;
            return uint16_t{0xFFFF};
        },
        [](uint16_t) { return uint16_t{0}; },
        [](uint16_t) { return uint16_t{0}; });
    check(result.exit == Exit::BelowBuildingBand,
          "out-of-range road fixture must still follow z gating");
    check(result.slab_probe_count == 2 && road_reads == 0,
          "out-of-range road probes must not read road words");
}

void test_product_side_collision_composition() {
    const skyroads::CarInsideSomethingInput input{
        0xABCD, 0x0002, 0x7480, 0x2800};
    const uint16_t right_edge_y =
        static_cast<uint16_t>(
            input.y + skyroads::kCarInsideSomethingRightEdgeYDelta);
    const uint16_t left_edge_y =
        static_cast<uint16_t>(
            input.y + skyroads::kCarInsideSomethingLeftEdgeYDelta);
    const auto right = skyroads::road_cell_offset(
        input.x_lo, input.x_hi, right_edge_y);
    const auto left = skyroads::road_cell_offset(
        input.x_lo, input.x_hi, left_edge_y);
    check(right.in_range && left.in_range,
          "composition fixture must keep both edge cells in range");
    check(right.offset != left.offset,
          "composition fixture must straddle a real lane boundary");

    std::map<uint16_t, uint16_t> road_words;
    road_words[right.offset] = 0x0100;
    road_words[left.offset] = 0x0000;
    std::vector<uint16_t> observed_offsets;
    const auto result = skyroads::car_inside_something(
        input,
        [&](const skyroads::RoadCellResult& road) {
            observed_offsets.push_back(road.offset);
            const auto found = road_words.find(road.offset);
            return found == road_words.end()
                ? uint16_t{0x0100}
                : found->second;
        },
        [](uint16_t) { return uint16_t{8}; },
        [](uint16_t) { return uint16_t{16}; });

    check(result.inside,
          "map-backed product composition fixture must be inside");
    check(observed_offsets.size() >= 3,
          "product composition must expose each actual road-cell read");
    check(observed_offsets[0] == right.offset &&
              observed_offsets[1] == left.offset,
          "product composition must call road lookup in right/left order");
}

} // namespace

int main() {
    test_car_inside_building_arms_and_lazy_reads();
    test_deviation_arithmetic_exhaustive();
    test_car_inside_something_control_flow();
    test_product_side_collision_composition();

    if (failures != 0) {
        std::cerr << failures
                  << " car_inside_something/car_inside_building test(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout
        << "car_inside_something 1010:1732 + "
           "car_inside_building 1010:1631: PASS\n";
    return EXIT_SUCCESS;
}
