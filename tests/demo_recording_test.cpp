#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "demo_controller.hpp"
#include "demo_recording.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

template <typename Exception, typename Action>
void check_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const Exception&) {
        return;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << message
                  << " (wrong exception: " << error.what() << ")\n";
        ++failures;
        return;
    }
    std::cerr << "FAIL: " << message << " (no exception)\n";
    ++failures;
}

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + path);
    input.seekg(0, std::ios::end);
    const std::streamoff end = input.tellg();
    if (end < 0) throw std::runtime_error("cannot size " + path);
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(end));
    if (!bytes.empty()) {
        input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!input) throw std::runtime_error("cannot read " + path);
    return bytes;
}

void write_file(
    const std::string& path, const std::vector<uint8_t>& bytes) {
    std::ofstream output(path, std::ios::binary);
    if (!output) throw std::runtime_error("cannot create " + path);
    if (!bytes.empty()) {
        output.write(
            reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!output) throw std::runtime_error("cannot write " + path);
}

void append_u16(std::vector<uint8_t>& bytes, uint16_t value) {
    bytes.push_back(static_cast<uint8_t>(value));
    bytes.push_back(static_cast<uint8_t>(value >> 8));
}

void test_complete_byte_decode() {
    for (unsigned value = 0; value <= 0xFF; ++value) {
        const uint8_t packed = static_cast<uint8_t>(value);
        const skyroads::DecodedDemoControl decoded =
            skyroads::decode_demo_control_byte(packed);
        const uint16_t expected_throttle =
            static_cast<uint16_t>((packed & 3u) - 1u);
        const uint16_t expected_steer =
            static_cast<uint16_t>(((packed >> 2) & 3u) - 1u);
        const uint16_t expected_jump =
            static_cast<uint16_t>((packed >> 4) & 1u);
        check(
            decoded.packed == packed &&
                decoded.throttle_word == expected_throttle &&
                decoded.steer_word == expected_steer &&
                decoded.jump_word == expected_jump,
            "packed value " + std::to_string(value) +
                " must preserve target word outputs");
        check(
            decoded.throttle() ==
                    static_cast<int16_t>(
                        static_cast<int>(packed & 3u) - 1) &&
                decoded.steer() ==
                    static_cast<int16_t>(
                        static_cast<int>((packed >> 2) & 3u) - 1) &&
                decoded.jump() == (expected_jump != 0),
            "packed value " + std::to_string(value) +
                " must map to signed semantic actions");

        const skyroads::DecodedDemoControl without_reserved =
            skyroads::decode_demo_control_byte(packed & 0x1Fu);
        check(
            decoded.throttle_word ==
                    without_reserved.throttle_word &&
                decoded.steer_word ==
                    without_reserved.steer_word &&
                decoded.jump_word ==
                    without_reserved.jump_word,
            "bits 5..7 must not affect target decoding");
    }

    const auto negative =
        skyroads::decode_demo_control_byte(0x00);
    check(
        negative.throttle_word == 0xFFFF &&
            negative.steer_word == 0xFFFF &&
            negative.throttle() == -1 &&
            negative.steer() == -1,
        "axis code zero must wrap to word FFFF and semantic -1");
    const auto extended =
        skyroads::decode_demo_control_byte(0x0F);
    check(
        extended.throttle_word == 2 &&
            extended.steer_word == 2,
        "axis code three must decode as +2 at the low-level seam");
}

void test_strict_failures(const std::vector<uint8_t>& asset) {
    check_throws<skyroads::DemoRecordingError>(
        [] {
            skyroads::DemoRecording::parse(
                skyroads::DemoByteView(nullptr, 1));
        },
        "non-empty null view must fail");
    check_throws<skyroads::DemoRecordingError>(
        [] {
            skyroads::DemoRecording::parse(
                std::vector<uint8_t>(
                    skyroads::kDemoRecordCount - 1, 5));
        },
        "short recording must fail");
    check_throws<skyroads::DemoRecordingError>(
        [] {
            skyroads::DemoRecording::parse(
                std::vector<uint8_t>(
                    skyroads::kDemoRecordCount + 1, 5));
        },
        "long recording must fail");

    for (const std::pair<uint8_t, const char*>& malformed :
         std::array<std::pair<uint8_t, const char*>, 3>{{
             {0x20, "reserved high bit"},
             {0x03, "throttle code three"},
             {0x0C, "steer code three"},
         }}) {
        std::vector<uint8_t> bytes = asset;
        bytes[123] = malformed.first;
        check_throws<skyroads::DemoRecordingError>(
            [&] { skyroads::DemoRecording::parse(bytes); },
            std::string(malformed.second) + " must fail");
    }
}

// The 1992 Cosmonaut 2 beta's DEMO.REC: shorter, with reserved bits set.
void test_prerelease() {
    std::vector<uint8_t> beta(5477, 0x05);
    beta[703] = 0xE5;
    beta[2675] = 0xF5;
    const skyroads::DemoRecording recording =
        skyroads::DemoRecording::parse_prerelease(beta);
    check(recording.size() == 5477, "prerelease keeps its length");
    check(recording.packed_record(703) == 0x05 &&
              recording.packed_record(2675) == 0x15,
          "prerelease drops only the reserved bits");
    check_throws<skyroads::DemoRecordingError>(
        [] { skyroads::DemoRecording::parse_prerelease({}); },
        "empty prerelease recording must fail");
    check_throws<skyroads::DemoRecordingError>(
        [] {
            skyroads::DemoRecording::parse_prerelease(
                std::vector<uint8_t>(skyroads::kDemoRecordCount + 1, 5));
        },
        "prerelease recording longer than the release must fail");
    check_throws<skyroads::DemoRecordingError>(
        [] {
            skyroads::DemoRecording::parse_prerelease(
                std::vector<uint8_t>(100, 0x03));
        },
        "prerelease throttle code three must still fail");
    check_throws<skyroads::DemoRecordingError>(
        [&] { skyroads::DemoRecording::parse(beta); },
        "the strict parser still rejects the beta shape");
}

std::vector<uint8_t> test_asset(
    const std::vector<uint8_t>& asset) {
    static constexpr std::array<std::pair<uint8_t, std::size_t>, 10>
        kHistogram{{
            {0x00, 1}, {0x01, 47}, {0x04, 231}, {0x05, 4419},
            {0x06, 583}, {0x09, 277}, {0x11, 135}, {0x15, 581},
            {0x16, 64}, {0x19, 60},
        }};

    skyroads::DemoRecording recording =
        skyroads::DemoRecording::parse(asset);
    check(
        recording.size() == skyroads::kDemoRecordCount,
        "asset must expose exactly 6,398 records");

    // Prove ownership instead of retaining a caller view.
    std::vector<uint8_t> disposable = asset;
    skyroads::DemoRecording owned =
        skyroads::DemoRecording::parse(disposable);
    disposable.assign(disposable.size(), 0xFF);
    check(
        owned.packed_record(1) == 0x05,
        "recording must retain an owned byte copy");

    std::array<std::size_t, 256> counts{};
    std::size_t transitions = 0;
    std::vector<uint8_t> canonical_actions;
    canonical_actions.reserve(
        skyroads::kDemoRecordCount * 5);
    for (std::size_t index = 0;
         index < recording.size(); ++index) {
        const uint8_t packed = recording.packed_record(index);
        ++counts[packed];
        if (index != 0 &&
            packed != recording.packed_record(index - 1)) {
            ++transitions;
        }

        const skyroads::DecodedDemoControl control =
            recording.record(index);
        append_u16(
            canonical_actions, control.throttle_word);
        append_u16(
            canonical_actions, control.steer_word);
        canonical_actions.push_back(
            static_cast<uint8_t>(control.jump_word));

        const uint32_t start = static_cast<uint32_t>(
            index * skyroads::kDemoProgressDivisor);
        const uint32_t end = static_cast<uint32_t>(
            start + skyroads::kDemoProgressDivisor - 1);
        check(
            recording.index_for_progress(start) == index &&
                recording.index_for_progress(end) == index,
            "record " + std::to_string(index) +
                " must own its complete progress interval");
    }
    for (const auto& expected : kHistogram) {
        check(
            counts[expected.first] == expected.second,
            "packed value " +
                std::to_string(expected.first) +
                " occurrence count must match");
        counts[expected.first] = 0;
    }
    std::size_t unexpected = 0;
    for (std::size_t count : counts) unexpected += count;
    check(
        unexpected == 0,
        "asset must contain only the ten pinned packed values");
    check(
        transitions == 77,
        "asset must retain its 77 control transitions");

    check(
        recording.index_for_progress(0) == 0 &&
            recording.index_for_progress(0x065F) == 0 &&
            recording.index_for_progress(0x0660) == 0 &&
            recording.index_for_progress(0x0665) == 0 &&
            recording.index_for_progress(0x0666) == 1,
        "target divisor must be exactly 0x0666");
    const uint32_t end_position = static_cast<uint32_t>(
        skyroads::kDemoRecordCount *
        skyroads::kDemoProgressDivisor);
    check(
        recording.index_for_progress(end_position - 1) ==
            skyroads::kDemoRecordCount - 1,
        "last record must include its final progress unit");
    check_throws<std::out_of_range>(
        [&] { recording.index_for_progress(end_position); },
        "first position beyond the recording must fail");
    check_throws<std::out_of_range>(
        [&] { recording.index_for_progress(UINT32_MAX); },
        "wrapped target address behavior must not escape strict bounds");
    check_throws<std::out_of_range>(
        [&] { recording.record(skyroads::kDemoRecordCount); },
        "record index 6,398 must fail");

    skyroads::DemoController controller(
        skyroads::DemoRecording::parse(asset));
    for (std::size_t index = 0;
         index < recording.size(); ++index) {
        const uint32_t position = static_cast<uint32_t>(
            index * skyroads::kDemoProgressDivisor);
        const skyroads::InputActions actual =
            controller.sample(position);
        const skyroads::DecodedDemoControl expected =
            recording.record(index);
        check(
            actual.throttle == expected.throttle() &&
                actual.steer == expected.steer() &&
                actual.jump == expected.jump(),
            "controller must map record " +
                std::to_string(index) +
                " to InputActions");
    }

    check(
        canonical_actions.size() ==
            skyroads::kDemoRecordCount * 5,
        "canonical action stream must use two words and one jump byte");
    return canonical_actions;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) {
        std::cerr
            << "usage: demo_recording_test DEMO.REC "
               "[decoded-actions.bin]\n";
        return 2;
    }
    try {
        test_complete_byte_decode();
        const std::vector<uint8_t> asset = read_file(argv[1]);
        test_strict_failures(asset);
        test_prerelease();
        const std::vector<uint8_t> actions = test_asset(asset);
        if (argc == 3) write_file(argv[2], actions);
    } catch (const std::exception& error) {
        std::cerr << "FAIL: unexpected exception: "
                  << error.what() << '\n';
        return 1;
    }
    if (failures != 0) {
        std::cerr << failures
                  << " demo recording test(s) failed\n";
        return 1;
    }
    std::cout
        << "PASS demo-recording records=6398 packed_values=256 "
           "progress_intervals=6398 transitions=77 "
           "negative_cases=9 detached=yes\n";
    return 0;
}
