#include <cstdint>
#include <cstdlib>
#include <iostream>

#include "car_inside_tunnel.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

bool same_road(const skyroads::RoadCellResult& lhs,
               const skyroads::RoadCellResult& rhs) {
    return lhs.in_range == rhs.in_range &&
           lhs.idx == rhs.idx &&
           lhs.rem128 == rhs.rem128 &&
           lhs.offset == rhs.offset &&
           lhs.rem46 == rhs.rem46 &&
           lhs.add_lhs == rhs.add_lhs &&
           lhs.add_rhs == rhs.add_rhs;
}

bool same_segment(const skyroads::CarInsideTunnelSegment& lhs,
                  const skyroads::CarInsideTunnelSegment& rhs) {
    return lhs.mirror == rhs.mirror &&
           lhs.raw == rhs.raw &&
           lhs.value == rhs.value &&
           lhs.remainder == rhs.remainder;
}

bool same_result(const skyroads::CarInsideTunnelResult& lhs,
                 const skyroads::CarInsideTunnelResult& rhs) {
    return lhs.inside_tunnel == rhs.inside_tunnel &&
           lhs.arm == rhs.arm &&
           same_road(lhs.road, rhs.road) &&
           lhs.road_word == rhs.road_word &&
           lhs.road_kind == rhs.road_kind &&
           same_segment(lhs.segment, rhs.segment) &&
           lhs.vertical_row == rhs.vertical_row &&
           lhs.clip.low == rhs.clip.low &&
           lhs.clip.high == rhs.clip.high &&
           lhs.clip_midpoint == rhs.clip_midpoint &&
           lhs.clip_parity == rhs.clip_parity;
}

skyroads::CarInsideTunnelResult evaluate(
    uint16_t cross, uint16_t height, uint16_t road_word,
    skyroads::CarInsideTunnelClipBounds clip) {
    const skyroads::CarInsideTunnelInput input{
        0, 0, cross, height};
    return skyroads::car_inside_tunnel(
        input,
        [road_word](const skyroads::RoadCellResult&) {
            return road_word;
        },
        [clip](uint16_t) {
            return clip;
        });
}

void test_overload_equivalence_and_exact_offset() {
    const skyroads::CarInsideTunnelInput input{
        0xABCD, 0x0002, 0x8000, 0x2800};
    const skyroads::RoadCellResult road = skyroads::road_cell_offset(
        input.track_lo, input.track_hi, input.cross);

    check(road.in_range, "equivalence fixture must address a road cell");
    check(road.idx == 161, "cross 0x8000 must select road index 161");
    check(road.offset == 0x164E,
          "road reader must receive exact row/lane offset 0x164E");

    unsigned explicit_road_reads = 0;
    unsigned explicit_clip_reads = 0;
    uint16_t explicit_offset = 0;
    uint16_t explicit_segment = 0;
    const skyroads::CarInsideTunnelResult explicit_result =
        skyroads::car_inside_tunnel(
            input, road,
            [&](const skyroads::RoadCellResult& cell) {
                ++explicit_road_reads;
                explicit_offset = cell.offset;
                return uint16_t{0x0100};
            },
            [&](uint16_t segment) {
                ++explicit_clip_reads;
                explicit_segment = segment;
                return skyroads::CarInsideTunnelClipBounds{10, 14};
            });

    unsigned composed_road_reads = 0;
    unsigned composed_clip_reads = 0;
    uint16_t composed_offset = 0;
    uint16_t composed_segment = 0;
    const skyroads::CarInsideTunnelResult composed_result =
        skyroads::car_inside_tunnel(
            input,
            [&](const skyroads::RoadCellResult& cell) {
                ++composed_road_reads;
                composed_offset = cell.offset;
                return uint16_t{0x0100};
            },
            [&](uint16_t segment) {
                ++composed_clip_reads;
                composed_segment = segment;
                return skyroads::CarInsideTunnelClipBounds{10, 14};
            });

    check(same_result(explicit_result, composed_result),
          "explicit-road and composed overloads must agree exactly");
    check(explicit_road_reads == 1 && composed_road_reads == 1,
          "each overload must read the addressed road word exactly once");
    check(explicit_clip_reads == 1 && composed_clip_reads == 1,
          "each overload must read clip bounds exactly once");
    check(explicit_offset == 0x164E && composed_offset == 0x164E,
          "both overloads must expose the exact road-word offset");
    check(explicit_segment == 1 && composed_segment == 1,
          "both overloads must expose the same mirrored clip segment");
}

void test_lazy_reads() {
    unsigned road_reads = 0;
    unsigned clip_reads = 0;
    const skyroads::CarInsideTunnelInput out_of_range{
        0, 0, 0x0000, 0x2800};
    const skyroads::CarInsideTunnelResult missing =
        skyroads::car_inside_tunnel(out_of_range,
        [&](const skyroads::RoadCellResult&) {
            ++road_reads;
            return uint16_t{0x0100};
        },
        [&](uint16_t) {
            ++clip_reads;
            return skyroads::CarInsideTunnelClipBounds{10, 14};
        });
    check(!missing.road.in_range,
          "lazy-read fixture must reject an out-of-range road coordinate");
    check(road_reads == 0,
          "out-of-range road lookup must not read a road word");
    check(clip_reads == 0,
          "out-of-range road lookup must not read clip bounds");

    road_reads = 0;
    clip_reads = 0;
    const skyroads::CarInsideTunnelInput in_range{
        0, 0, 0x8000, 0x2800};
    const skyroads::CarInsideTunnelResult unsupported =
        skyroads::car_inside_tunnel(in_range,
        [&](const skyroads::RoadCellResult&) {
            ++road_reads;
            return uint16_t{0x0200};
        },
        [&](uint16_t) {
            ++clip_reads;
            return skyroads::CarInsideTunnelClipBounds{10, 14};
        });
    check(unsupported.arm ==
              skyroads::CarInsideTunnelArm::UnsupportedRoadKind,
          "kind 0x0200 must use the unsupported arm");
    check(road_reads == 1,
          "in-range unsupported kind must read its road word once");
    check(clip_reads == 0,
          "unsupported kind must not read clip bounds");

    road_reads = 0;
    clip_reads = 0;
    const skyroads::CarInsideTunnelResult supported =
        skyroads::car_inside_tunnel(in_range,
        [&](const skyroads::RoadCellResult&) {
            ++road_reads;
            return uint16_t{0x0100};
        },
        [&](uint16_t) {
            ++clip_reads;
            return skyroads::CarInsideTunnelClipBounds{10, 14};
        });
    check(supported.arm ==
              skyroads::CarInsideTunnelArm::ComparedClipMidpoint,
          "supported kind must reach the clip comparison");
    check(road_reads == 1 && clip_reads == 1,
          "supported kind must read one road word and one clip pair");
}

void test_supported_and_unsupported_kinds() {
    const skyroads::CarInsideTunnelInput input{
        0, 0, 0x8000, 0x2800};
    for (uint16_t nibble = 0; nibble != 16; ++nibble) {
        const uint16_t kind = static_cast<uint16_t>(nibble << 8);
        const uint16_t road_word = static_cast<uint16_t>(kind | 0x00A5);
        unsigned clip_reads = 0;
        const skyroads::CarInsideTunnelResult result =
            skyroads::car_inside_tunnel(input,
            [road_word](const skyroads::RoadCellResult&) {
                return road_word;
            },
            [&](uint16_t) {
                ++clip_reads;
                return skyroads::CarInsideTunnelClipBounds{10, 14};
            });
        const bool supported =
            kind == skyroads::kCarInsideTunnelRoadKindLow ||
            kind == skyroads::kCarInsideTunnelRoadKindMiddle ||
            kind == skyroads::kCarInsideTunnelRoadKindHigh;
        check(result.road_kind == kind,
              "road-kind mask must preserve exactly bits 8..11");
        check(
            skyroads::car_inside_tunnel_supported_road_kind(kind) ==
                supported,
              "supported-kind predicate must accept only 1, 3, and 5");
        check(
            result.arm ==
                (supported
                     ? skyroads::CarInsideTunnelArm::ComparedClipMidpoint
                     : skyroads::CarInsideTunnelArm::UnsupportedRoadKind),
            "semantic arm must follow the recovered road-kind set");
        check(clip_reads == (supported ? 1u : 0u),
              "only supported road kinds may read clip bounds");
    }
}

void test_segment_mirror_cases() {
    struct Case {
        uint16_t cross;
        skyroads::CarInsideTunnelMirror mirror;
        uint16_t remainder;
        uint16_t raw;
        uint16_t value;
    };
    constexpr Case cases[] = {
        {0x7F80, skyroads::CarInsideTunnelMirror::None, 22, 1, 1},
        {0x8000, skyroads::CarInsideTunnelMirror::Zero, 23, 0, 1},
        {0x2480, skyroads::CarInsideTunnelMirror::Negative, 24, 0xFFFF, 2},
    };
    for (const Case& expected : cases) {
        const skyroads::CarInsideTunnelSegment actual =
            skyroads::car_inside_tunnel_segment(expected.cross);
        check(actual.mirror == expected.mirror,
              "segment arithmetic must select the expected mirror route");
        check(actual.remainder == expected.remainder,
              "segment arithmetic must preserve the divide remainder");
        check(actual.raw == expected.raw,
              "segment arithmetic must preserve the pre-mirror value");
        check(actual.value == expected.value,
              "segment arithmetic must reproduce the mirrored value");
    }
}

void test_exhaustive_segment_invariant() {
    bool saw_none = false;
    bool saw_zero = false;
    bool saw_negative = false;
    for (uint32_t cross = 0; cross <= 0xFFFFu; ++cross) {
        const skyroads::CarInsideTunnelSegment segment =
            skyroads::car_inside_tunnel_segment(
                static_cast<uint16_t>(cross));
        if (segment.value < 1 || segment.value > 23 ||
            segment.value > skyroads::kCarInsideTunnelSegmentLimit) {
            std::cerr << "FAIL: segment invariant at cross 0x"
                      << std::hex << cross << std::dec
                      << " produced value " << segment.value << '\n';
            ++failures;
            break;
        }
        saw_none |=
            segment.mirror == skyroads::CarInsideTunnelMirror::None;
        saw_zero |=
            segment.mirror == skyroads::CarInsideTunnelMirror::Zero;
        saw_negative |=
            segment.mirror == skyroads::CarInsideTunnelMirror::Negative;
    }
    check(saw_none && saw_zero && saw_negative,
          "exhaustive sweep must exercise all three mirror routes");
}

void test_clip_comparison_boundaries() {
    struct Case {
        uint16_t height;
        uint16_t expected_row;
        bool expected_inside_tunnel;
    };
    constexpr Case cases[] = {
        {0x2780, 11, true},
        {0x2800, 12, false},
        {0x2880, 13, false},
    };
    for (const Case& expected : cases) {
        const skyroads::CarInsideTunnelResult result = evaluate(
            0x8000, expected.height, 0x0100, {10, 14});
        check(result.vertical_row == expected.expected_row,
              "height boundary must map to the expected vertical row");
        check(result.clip_midpoint == 12,
              "bounds 10/14 must produce midpoint 12");
        check(result.clip_parity == 0,
              "bounds 10/14 must produce even parity");
        check(
            result.inside_tunnel == expected.expected_inside_tunnel,
            "tunnel decision must use strict row < midpoint comparison");
    }
}

void test_wrapped_midpoint_and_parity() {
    const skyroads::CarInsideTunnelResult odd = evaluate(
        0x8000, 0x2200, 0x0100, {0x0002, 0xFFFF});
    check(odd.clip_midpoint == 0,
          "wrapped total 0x0001 must produce midpoint zero");
    check(odd.clip_parity == 1,
          "wrapped total 0x0001 must preserve odd parity");
    check(!odd.inside_tunnel,
          "row zero must not be inside at wrapped midpoint zero");

    const skyroads::CarInsideTunnelResult even = evaluate(
        0x8000, 0x2200, 0x0100, {0x0003, 0xFFFF});
    check(even.clip_midpoint == 1,
          "wrapped total 0x0002 must produce midpoint one");
    check(even.clip_parity == 0,
          "wrapped total 0x0002 must preserve even parity");
    check(even.inside_tunnel,
          "row zero must be inside below wrapped midpoint one");
}

} // namespace

int main() {
    test_overload_equivalence_and_exact_offset();
    test_lazy_reads();
    test_supported_and_unsupported_kinds();
    test_segment_mirror_cases();
    test_exhaustive_segment_invariant();
    test_clip_comparison_boundaries();
    test_wrapped_midpoint_and_parity();

    if (failures != 0) {
        std::cerr << failures
                  << " car-inside-tunnel test(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "car inside tunnel: PASS\n";
    return EXIT_SUCCESS;
}
