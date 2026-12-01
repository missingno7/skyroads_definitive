// Detached cold-start product replay and full-frame comparison contract.
#pragma once

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "gameplay_visual_assets.hpp"
#include "product_config.hpp"
#include "product_replay.hpp"

namespace skyroads {

enum class ProductColdReplayEventKind : uint8_t {
    Keys,
    Mouse,
};

enum class ProductReplayBootstrap : uint8_t {
    ColdStart,
    MainMenu,
    LevelSelect,
};

struct ProductColdReplayEvent {
    ProductColdReplayEventKind kind =
        ProductColdReplayEventKind::Keys;
    uint64_t ordinal = 0;
    std::vector<uint8_t> scancodes;
    double mouse_u = 0.5;
    double mouse_v = 0.5;
    uint16_t mouse_buttons = 0;
};

struct ProductColdReplayTape {
    std::string target_sha256;
    std::string base_state_digest;
    ProductReplayBootstrap bootstrap =
        ProductReplayBootstrap::ColdStart;
    uint16_t bootstrap_menu_cursor = 0;
    uint16_t bootstrap_level = 0;
    uint8_t bootstrap_timer_count = 0;
    uint64_t end_ordinal = 0;
    std::vector<uint8_t> initial_config;
    std::vector<ProductColdReplayEvent> events;
    std::vector<uint64_t> frame_rgb_digests;
    std::vector<uint64_t> frame_index_digests;
    std::vector<uint64_t> frame_palette_digests;
};

inline ProductColdReplayTape load_product_cold_replay_tape(
    const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error(
            "cannot open cold replay tape: " + path);
    }
    std::string magic;
    std::getline(input, magic);
    const bool has_bootstrap =
        magic == "SKYROADS_COLD_REPLAY_V4";
    const bool has_initial_config =
        has_bootstrap ||
        magic == "SKYROADS_COLD_REPLAY_V3";
    const bool has_component_digests =
        has_initial_config ||
        magic == "SKYROADS_COLD_REPLAY_V2";
    if (!has_component_digests &&
        magic != "SKYROADS_COLD_REPLAY_V1") {
        throw std::runtime_error(
            "cold replay tape has an unknown format");
    }
    ProductColdReplayTape tape;
    product_replay_detail::require_tag(input, "target");
    input >> tape.target_sha256;
    if (tape.target_sha256 != kProductReplayTargetSha256) {
        throw std::runtime_error(
            "cold replay target identity differs");
    }
    product_replay_detail::require_tag(input, "base");
    input >> tape.base_state_digest;
    if (has_bootstrap) {
        product_replay_detail::require_tag(input, "bootstrap");
        std::string bootstrap;
        unsigned level = 0;
        unsigned timer_count = 0;
        input >> bootstrap >> level >> timer_count;
        if (timer_count > 9u) {
            throw std::out_of_range(
                "cold replay bootstrap timer count is invalid");
        }
        tape.bootstrap_timer_count =
            static_cast<uint8_t>(timer_count);
        if (bootstrap == "cold") {
            if (level != 0) {
                throw std::out_of_range(
                    "cold replay bootstrap level is invalid");
            }
            tape.bootstrap = ProductReplayBootstrap::ColdStart;
        } else if (bootstrap == "main-menu") {
            if (level >= 3u) {
                throw std::out_of_range(
                    "main-menu replay bootstrap is invalid");
            }
            tape.bootstrap = ProductReplayBootstrap::MainMenu;
            tape.bootstrap_menu_cursor =
                static_cast<uint16_t>(level);
        } else if (bootstrap == "level-select") {
            if (level >= kProductLevelCount) {
                throw std::out_of_range(
                    "level-select replay bootstrap is invalid");
            }
            tape.bootstrap = ProductReplayBootstrap::LevelSelect;
            tape.bootstrap_level = static_cast<uint16_t>(level);
        } else {
            throw std::runtime_error(
                "cold replay bootstrap is unknown");
        }
    }
    product_replay_detail::require_tag(input, "end");
    input >> tape.end_ordinal;
    if (tape.end_ordinal == 0 ||
        tape.end_ordinal > 10'000'000u) {
        throw std::out_of_range(
            "cold replay end ordinal is invalid");
    }
    tape.frame_rgb_digests.assign(
        static_cast<std::size_t>(tape.end_ordinal), 0);
    tape.frame_index_digests.assign(
        static_cast<std::size_t>(tape.end_ordinal), 0);
    tape.frame_palette_digests.assign(
        static_cast<std::size_t>(tape.end_ordinal), 0);
    uint64_t expected_frame = 0;
    std::string tag;
    while (input >> tag) {
        if (tag == "config") {
            if (!has_initial_config ||
                !tape.initial_config.empty()) {
                throw std::runtime_error(
                    "cold replay has an unexpected config record");
            }
            std::size_t count = 0;
            std::string encoded;
            input >> count >> encoded;
            if (count == 0 || count > 4096u ||
                encoded.size() != count * 2u) {
                throw std::out_of_range(
                    "cold replay config record is invalid");
            }
            const auto nibble = [](char value) -> uint8_t {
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
                    "cold replay config is not hexadecimal");
            };
            tape.initial_config.reserve(count);
            for (std::size_t index = 0; index < count; ++index) {
                tape.initial_config.push_back(static_cast<uint8_t>(
                    nibble(encoded[index * 2u]) * 16u +
                    nibble(encoded[index * 2u + 1u])));
            }
        } else if (tag == "keys") {
            ProductColdReplayEvent event;
            event.kind = ProductColdReplayEventKind::Keys;
            std::size_t count = 0;
            input >> event.ordinal >> count;
            if (event.ordinal >= tape.end_ordinal ||
                count > 256u) {
                throw std::out_of_range(
                    "cold replay key event is invalid");
            }
            event.scancodes.reserve(count);
            for (std::size_t index = 0; index < count; ++index) {
                unsigned scan = 0;
                input >> scan;
                if (scan > 255u) {
                    throw std::out_of_range(
                        "cold replay scancode is invalid");
                }
                event.scancodes.push_back(
                    static_cast<uint8_t>(scan));
            }
            tape.events.push_back(std::move(event));
        } else if (tag == "mouse") {
            ProductColdReplayEvent event;
            event.kind = ProductColdReplayEventKind::Mouse;
            input >> event.ordinal
                  >> event.mouse_u
                  >> event.mouse_v
                  >> event.mouse_buttons;
            if (event.ordinal >= tape.end_ordinal ||
                event.mouse_u < 0.0 || event.mouse_u > 1.0 ||
                event.mouse_v < 0.0 || event.mouse_v > 1.0) {
                throw std::out_of_range(
                    "cold replay mouse event is invalid");
            }
            tape.events.push_back(std::move(event));
        } else if (tag == "frame") {
            uint64_t ordinal = 0;
            int width = 0;
            int height = 0;
            uint64_t digest = 0;
            input >> ordinal >> width >> height
                  >> std::hex >> digest >> std::dec;
            uint64_t index_digest = 0;
            uint64_t palette_digest = 0;
            if (has_component_digests) {
                input >> std::hex
                      >> index_digest
                      >> palette_digest
                      >> std::dec;
            }
            if (ordinal != expected_frame ||
                width != static_cast<int>(kFaithfulWidth) ||
                height != static_cast<int>(kFaithfulHeight)) {
                throw std::runtime_error(
                    "cold replay frame sequence/geometry differs");
            }
            tape.frame_rgb_digests[
                static_cast<std::size_t>(ordinal)] = digest;
            tape.frame_index_digests[
                static_cast<std::size_t>(ordinal)] = index_digest;
            tape.frame_palette_digests[
                static_cast<std::size_t>(ordinal)] = palette_digest;
            ++expected_frame;
        } else {
            throw std::runtime_error(
                "cold replay contains an unknown record: " + tag);
        }
    }
    if (!input.eof() || expected_frame != tape.end_ordinal) {
        throw std::runtime_error(
            "cold replay is truncated");
    }
    if (has_initial_config && tape.initial_config.empty()) {
        throw std::runtime_error(
            "cold replay omits its initial config");
    }
    return tape;
}

inline uint64_t product_indexed_rgb_digest(
    const IndexedFrame& frame,
    const GameplayPalette& palette) {
    uint64_t value = UINT64_C(14695981039346656037);
    const auto append = [&](uint8_t byte) {
        value ^= byte;
        value *= UINT64_C(1099511628211);
    };
    for (uint8_t index : frame) {
        const PicturePaletteColor& color = palette[index];
        for (uint8_t component :
             {color.red, color.green, color.blue}) {
            if (component > 63u) {
                throw std::out_of_range(
                    "cold replay palette component exceeds DAC range");
            }
            append(static_cast<uint8_t>(
                static_cast<unsigned>(component << 2) |
                static_cast<unsigned>(component >> 4)));
        }
    }
    return value;
}

inline uint64_t product_index_digest(
    const IndexedFrame& frame) {
    uint64_t value = UINT64_C(14695981039346656037);
    for (uint8_t byte : frame) {
        value ^= byte;
        value *= UINT64_C(1099511628211);
    }
    return value;
}

inline uint64_t product_palette_digest(
    const GameplayPalette& palette) {
    uint64_t value = UINT64_C(14695981039346656037);
    for (const PicturePaletteColor& color : palette) {
        for (uint8_t component :
             {color.red, color.green, color.blue}) {
            if (component > 63u) {
                throw std::out_of_range(
                    "cold replay palette component exceeds DAC range");
            }
            const uint8_t expanded = static_cast<uint8_t>(
                static_cast<unsigned>(component << 2) |
                static_cast<unsigned>(component >> 4));
            value ^= expanded;
            value *= UINT64_C(1099511628211);
        }
    }
    return value;
}

} // namespace skyroads
