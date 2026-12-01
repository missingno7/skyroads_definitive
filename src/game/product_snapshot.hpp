// Detached, typed gameplay fixture consumed by the development verifier.
//
// A development bridge may read DOS memory and produce this file, but the
// verifier only sees named gameplay state.  No CPU, segment, address, or
// PortForge type crosses this boundary, and this codec is not compiled into
// the shipping product.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "native_import_state.hpp"
#include "roads_archive.hpp"

namespace skyroads {

inline constexpr const char* kNativeImportFixtureFormat =
    "SKYROADS_NATIVE_IMPORT_FIXTURE_V4";
inline constexpr const char* kProductTargetSha256 =
    "ce1b1ec1688eb853b6fbb11614793d8c4bef563b0d31e5cbd76cd1801832ec0f";
struct ProductSnapshotFixture {
    std::string target_sha256;
    std::string source_memory_sha256;
    std::string oracle_frame_sha256;
    std::uint64_t source_frame_ordinal = 0;
    std::array<std::uint8_t, 320u * 200u> oracle_pixels{};
    std::array<std::uint8_t, 256u * 3u> oracle_palette{};
    NativeImportState import_state{};
};

namespace product_snapshot_detail {

inline void require_label(
    std::istream& input, const char* expected) {
    std::string actual;
    if (!(input >> actual) || actual != expected) {
        throw std::runtime_error(
            "native snapshot: expected field '" +
            std::string(expected) + "'");
    }
}

inline NativeImportPhase parse_phase(
    const std::string& value) {
    if (value == "after-display-controls") {
        return NativeImportPhase::AfterDisplayControls;
    }
    throw std::runtime_error(
        "native snapshot: unsupported resume phase '" +
        value + "'");
}

inline uint8_t hex_nibble(char value) {
    if (value >= '0' && value <= '9') {
        return static_cast<uint8_t>(value - '0');
    }
    if (value >= 'a' && value <= 'f') {
        return static_cast<uint8_t>(value - 'a' + 10);
    }
    if (value >= 'A' && value <= 'F') {
        return static_cast<uint8_t>(value - 'A' + 10);
    }
    throw std::runtime_error(
        "native snapshot: byte array contains non-hex data");
}

template <std::size_t Size>
inline void decode_hex_bytes(
    const std::string& encoded,
    std::array<std::uint8_t, Size>& output,
    const char* field) {
    if (encoded.size() != output.size() * 2u) {
        throw std::runtime_error(
            std::string("native snapshot: ") + field +
            " byte count differs");
    }
    for (std::size_t index = 0; index < output.size(); ++index) {
        output[index] = static_cast<std::uint8_t>(
            (hex_nibble(encoded[index * 2u]) << 4u) |
            hex_nibble(encoded[index * 2u + 1u]));
    }
}

} // namespace product_snapshot_detail

inline ProductSnapshotFixture load_product_snapshot_fixture(
    const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error(
            "native snapshot is unavailable: " + path.string());
    }

    std::string format;
    if (!(input >> format) || format != kNativeImportFixtureFormat) {
        throw std::runtime_error(
            "native snapshot: unsupported or missing format");
    }

    ProductSnapshotFixture result;
    NativeImportState& state_import = result.import_state;
    product_snapshot_detail::require_label(input, "import-version");
    input >> state_import.version;
    if (state_import.version != kNativeImportStateVersion) {
        throw std::runtime_error(
            "native snapshot: unsupported import-state version");
    }
    product_snapshot_detail::require_label(input, "target");
    input >> result.target_sha256;
    if (result.target_sha256 != kProductTargetSha256) {
        throw std::runtime_error(
            "native snapshot: original program identity differs");
    }
    product_snapshot_detail::require_label(input, "source-memory");
    input >> result.source_memory_sha256;
    if (result.source_memory_sha256.size() != 64u) {
        throw std::runtime_error(
            "native snapshot: invalid source memory fingerprint");
    }
    product_snapshot_detail::require_label(input, "source-frame");
    input >> result.source_frame_ordinal;
    product_snapshot_detail::require_label(input, "oracle-frame");
    input >> result.oracle_frame_sha256;
    if (result.oracle_frame_sha256.size() != 64u) {
        throw std::runtime_error(
            "native snapshot: invalid oracle frame fingerprint");
    }

    product_snapshot_detail::require_label(input, "level");
    input >> state_import.playable_level;
    if (state_import.playable_level >= kPlayableLevelCount) {
        throw std::runtime_error(
            "native snapshot: playable level is out of range");
    }

    product_snapshot_detail::require_label(input, "phase");
    std::string phase;
    input >> phase;
    state_import.phase = product_snapshot_detail::parse_phase(phase);

    product_snapshot_detail::require_label(input, "timer-count");
    unsigned timer_count = 0;
    input >> timer_count;
    if (timer_count > 9u) {
        throw std::runtime_error(
            "native snapshot: timer divider is out of range");
    }
    state_import.timer_count = static_cast<uint8_t>(timer_count);

    product_snapshot_detail::require_label(input, "visible-page");
    input >> state_import.visible_page;
    if (state_import.visible_page > 1u) {
        throw std::runtime_error(
            "native snapshot: video page is out of range");
    }

    product_snapshot_detail::require_label(input, "control-device");
    unsigned control_device = 0;
    input >> control_device;
    if (control_device >
        static_cast<unsigned>(GameplayControlDevice::Demo)) {
        throw std::runtime_error(
            "native snapshot: control device is out of range");
    }
    state_import.control_device =
        static_cast<GameplayControlDevice>(control_device);

    product_snapshot_detail::require_label(input, "config");
    unsigned adjust_jumps = 0;
    input >> state_import.config.road_length
          >> state_import.config.gravity
          >> state_import.config.oxygen_time
          >> state_import.config.fuel_distance
          >> adjust_jumps;
    if (adjust_jumps > 1u) {
        throw std::runtime_error(
            "native snapshot: invalid adjust-jumps flag");
    }
    state_import.config.adjust_jumps = adjust_jumps != 0;

    GameplayState& state = state_import.session.gameplay;
    product_snapshot_detail::require_label(input, "state");
    unsigned crash = 0;
    input >> state.position.x
          >> state.position.y
          >> state.position.z
          >> state.forward_velocity
          >> state.steering_angle
          >> state.sink_velocity
          >> state.vertical_velocity
          >> state.jump_velocity_adjustment
          >> state.current_jump_adjusted
          >> state.fuel
          >> state.oxygen
          >> crash
          >> state.crash_time
          >> state.burning_time
          >> state.vertical_acceleration
          >> state.clock
          >> state.sound_started_at;
    if (crash > static_cast<unsigned>(CrashType::Abort)) {
        throw std::runtime_error(
            "native snapshot: crash state is out of range");
    }
    state.crash = static_cast<CrashType>(crash);

    GameplayPersistent& persistent = state_import.session.persistent;
    product_snapshot_detail::require_label(input, "persistent");
    input >> persistent.jump_adjusted
          >> persistent.jumping
          >> persistent.jump_start_height
          >> persistent.on_ground
          >> persistent.slippery
          >> persistent.sticky
          >> persistent.sink_distance
          >> persistent.previous_target_height;

    product_snapshot_detail::require_label(input, "session");
    input >> state_import.session.computed_time
          >> state_import.session.frame_time
          >> state_import.session.last_demo_controls
          >> state_import.session.previous_warning_blink;

    product_snapshot_detail::require_label(input, "hud-caches");
    input >> state_import.displayed_speed
          >> state_import.displayed_oxygen
          >> state_import.displayed_fuel;
    if (state_import.displayed_speed > 34u ||
        state_import.displayed_oxygen > 10u ||
        state_import.displayed_fuel > 10u) {
        throw std::runtime_error(
            "native snapshot: HUD cache is out of range");
    }
    FaithfulVgaPresentationState& vga =
        state_import.faithful_vga;
    product_snapshot_detail::require_label(
        input, "vga-presentation");
    unsigned initialized = 0;
    unsigned current_mask_tail = 0;
    input >> initialized
          >> vga.last_road_phase
          >> vga.last_car_offset
          >> vga.last_shadow_offset
          >> current_mask_tail;
    if (initialized != 1u || current_mask_tail > 2u) {
        throw std::runtime_error(
            "native snapshot: invalid VGA presentation header");
    }
    vga.initialized = true;
    vga.current_car_mask_tail =
        static_cast<uint8_t>(current_mask_tail);

    product_snapshot_detail::require_label(
        input, "last-car-mask-hex");
    std::string last_car_mask_hex;
    input >> last_car_mask_hex;
    product_snapshot_detail::decode_hex_bytes(
        last_car_mask_hex,
        vga.last_car_mask,
        "last car mask");
    if (std::any_of(
            vga.last_car_mask.begin(),
            vga.last_car_mask.end(),
            [](uint8_t value) { return value > 2u; })) {
        throw std::runtime_error(
            "native snapshot: last car mask is outside domain 0..2");
    }

    product_snapshot_detail::require_label(
        input, "vga-staging-hex");
    std::string vga_staging_hex;
    input >> vga_staging_hex;
    product_snapshot_detail::decode_hex_bytes(
        vga_staging_hex,
        vga.staging_pixels,
        "VgaBuf");

    product_snapshot_detail::require_label(
        input, "visible-frame-hex");
    std::string visible_frame_hex;
    input >> visible_frame_hex;
    product_snapshot_detail::decode_hex_bytes(
        visible_frame_hex,
        vga.visible_pixels,
        "visible VGA frame");

    product_snapshot_detail::require_label(
        input, "oracle-pixels-hex");
    std::string oracle_pixels_hex;
    input >> oracle_pixels_hex;
    product_snapshot_detail::decode_hex_bytes(
        oracle_pixels_hex,
        result.oracle_pixels,
        "oracle framebuffer");

    product_snapshot_detail::require_label(
        input, "oracle-palette-hex");
    std::string oracle_palette_hex;
    input >> oracle_palette_hex;
    product_snapshot_detail::decode_hex_bytes(
        oracle_palette_hex,
        result.oracle_palette,
        "oracle palette");
    if (vga.visible_pixels != result.oracle_pixels) {
        throw std::runtime_error(
            "native snapshot: imported visible frame differs from "
            "verifier Oracle frame");
    }

    product_snapshot_detail::require_label(input, "end");
    if (!input) {
        throw std::runtime_error(
            "native snapshot: truncated typed state");
    }
    std::string trailing;
    if (input >> trailing) {
        throw std::runtime_error(
            "native snapshot: unexpected trailing data");
    }
    return result;
}

} // namespace skyroads
