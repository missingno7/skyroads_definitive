#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "faithful_frame.hpp"
#include "hud_segment_archive.hpp"
#include "picture_archive.hpp"
#include "roads_archive.hpp"
#include "trek_archive.hpp"

namespace {

[[noreturn]] void fail(const std::string& message) {
    throw std::runtime_error(message);
}

void check(bool condition, const std::string& message) {
    if (!condition) fail(message);
}

template <typename Function>
void expect_failure(
    Function function, const std::string& fragment) {
    try {
        function();
    } catch (const std::exception& error) {
        if (std::string(error.what()).find(fragment) ==
            std::string::npos) {
            fail(
                "wrong failure text: expected '" + fragment +
                "', got '" + error.what() + "'");
        }
        return;
    }
    fail("expected failure containing '" + fragment + "'");
}

std::vector<uint8_t> read_file(
    const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) fail("cannot open " + path.string());
    input.seekg(0, std::ios::end);
    const std::streamoff length = input.tellg();
    if (length < 0) fail("cannot size " + path.string());
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(length));
    if (!bytes.empty()) {
        input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!input) fail("cannot read " + path.string());
    return bytes;
}

skyroads::GameplayVisualAssets load_assets(
    const std::filesystem::path& root) {
    std::array<
        skyroads::PictureArchive,
        skyroads::kGameplayWorldCount> worlds;
    for (std::size_t index = 0; index != worlds.size(); ++index) {
        worlds[index] = skyroads::decode_picture_archive(
            read_file(
                root /
                ("WORLD" + std::to_string(index) + ".LZS")));
    }
    return skyroads::GameplayVisualAssets::create(
        skyroads::decode_picture_archive(
            read_file(root / "CARS.LZS")),
        skyroads::decode_picture_archive(
            read_file(root / "DASHBRD.LZS")),
        std::move(worlds),
        skyroads::decode_hud_segment_archive(
            read_file(root / "SPEED.DAT"), 34),
        skyroads::decode_hud_segment_archive(
            read_file(root / "OXY_DISP.DAT"), 10),
        skyroads::decode_hud_segment_archive(
            read_file(root / "FUL_DISP.DAT"), 10));
}

std::vector<uint8_t> serialize_road(
    const skyroads::DecodedRoadLevel& level) {
    std::vector<uint8_t> bytes;
    bytes.reserve(level.decoded_byte_count());
    for (const skyroads::RoadRow& row : level.rows) {
        for (const uint16_t word : row) {
            bytes.push_back(static_cast<uint8_t>(word));
            bytes.push_back(static_cast<uint8_t>(word >> 8));
        }
    }
    return bytes;
}

struct Fnv1a64 {
    uint64_t value = UINT64_C(14695981039346656037);

    void byte(uint8_t item) {
        value ^= item;
        value *= UINT64_C(1099511628211);
    }

    void word(uint16_t item) {
        byte(static_cast<uint8_t>(item));
        byte(static_cast<uint8_t>(item >> 8));
    }

    std::string hex() const {
        std::ostringstream output;
        output << std::hex << std::setfill('0')
               << std::setw(16) << value;
        return output.str();
    }
};

std::size_t difference_count(
    const skyroads::IndexedFrame& lhs,
    const skyroads::IndexedFrame& rhs) {
    std::size_t differences = 0;
    for (std::size_t index = 0; index != lhs.size(); ++index) {
        if (lhs[index] != rhs[index]) ++differences;
    }
    return differences;
}

std::size_t palette_difference_count(
    const skyroads::GameplayPalette& lhs,
    const skyroads::GameplayPalette& rhs) {
    std::size_t differences = 0;
    for (std::size_t index = 0; index != lhs.size(); ++index) {
        if (lhs[index].red != rhs[index].red ||
            lhs[index].green != rhs[index].green ||
            lhs[index].blue != rhs[index].blue) {
            ++differences;
        }
    }
    return differences;
}

std::size_t world_for_archive(std::size_t archive) {
    return archive == 0 ? 0 : (archive - 1u) / 3u;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr
            << "usage: faithful_frame_test <asset-directory>\n";
        return 2;
    }

    try {
        const std::filesystem::path assets_root = argv[1];
        const skyroads::GameplayVisualAssets assets =
            load_assets(assets_root);
        const skyroads::TrekArchive trek =
            skyroads::TrekArchive::parse(
                read_file(assets_root / "TREKDAT.LZS"));
        const skyroads::RoadsArchive roads =
            skyroads::RoadsArchive::parse(
                read_file(assets_root / "ROADS.LZS"));
        check(
            roads.level_count() == 31,
            "ROADS archive level count differs");

        Fnv1a64 frames;
        Fnv1a64 palettes;
        Fnv1a64 dashboard;
        std::size_t rendered_frames = 0;
        std::size_t rendered_pixels = 0;
        std::size_t allscreen_checks = 0;
        std::array<bool, 35> speed_seen{};
        std::array<bool, 11> oxygen_seen{};
        std::array<bool, 11> fuel_seen{};
        std::array<bool, 30> distance_seen{};
        std::array<bool, 2> adjust_seen{};
        std::array<bool, 2> warning_seen{};

        for (std::size_t archive = 0;
             archive != roads.level_count(); ++archive) {
            const skyroads::DecodedRoadLevel level =
                roads.decode(archive);
            const std::vector<uint8_t> road =
                serialize_road(level);
            const std::vector<uint8_t> road_before = road;
            const std::size_t world =
                world_for_archive(archive);

            for (std::size_t phase = 0; phase != 8; ++phase) {
                const std::size_t usable_rows =
                    level.rows.size() > 24
                        ? level.rows.size() - 12u
                        : 12u;
                const std::size_t row =
                    std::min<std::size_t>(
                        12u +
                            (archive * 13u + phase * 7u) %
                                std::max<std::size_t>(
                                    usable_rows - 11u, 1u),
                        usable_rows);
                skyroads::FaithfulFrameInput input;
                input.world = world;
                input.road_palette = level.palette;
                input.screen_x = static_cast<uint16_t>(
                    128u +
                    (archive * 17u + phase * 31u) % 260u);
                input.road_phase = static_cast<uint16_t>(
                    row * 8u + phase);
                input.screen_z = static_cast<uint16_t>(
                    54u +
                    (archive * 5u + phase * 9u) % 58u);
                input.shadow_height = static_cast<uint16_t>(
                    ((archive + phase) % 6u) * 5u);
                input.all_screen =
                    phase == (archive & 7u);
                input.road = {
                    road.data(), road.size(), 0,
                };
                input.ship_frame =
                    (archive * 19u + phase * 11u) %
                    skyroads::kShipFrameCount;

                input.hud.forward_velocity =
                    static_cast<int32_t>(
                        ((archive * 8u + phase * 5u) % 35u) *
                        (skyroads::kMaximumForwardVelocity / 34));
                input.hud.jump_velocity_adjustment =
                    phase == 7 ? 100 : 0;
                input.hud.oxygen = static_cast<uint16_t>(
                    ((archive + phase * 3u) % 11u) * 3000u);
                input.hud.fuel = static_cast<uint16_t>(
                    ((archive * 2u + phase * 5u) % 11u) *
                    3000u);
                const uint32_t available =
                    static_cast<uint32_t>(
                        level.rows.size() - 3u) << 16;
                input.hud.track_position =
                    skyroads::kGameplayStart +
                    static_cast<uint32_t>(
                        (static_cast<uint64_t>(available) *
                         ((archive * 7u + phase * 3u) % 31u)) /
                        31u);
                input.hud.road_length =
                    static_cast<uint16_t>(level.rows.size());
                input.hud.gravity = level.config.gravity;
                input.hud.current_jump_adjusted =
                    static_cast<uint16_t>(
                        (archive + phase) & 1u);
                if ((archive + phase) % 9u == 0) {
                    input.hud.crash =
                        skyroads::CrashType::OxygenOut;
                    input.hud.clock = 5;
                } else if ((archive + phase) % 11u == 0) {
                    input.hud.crash =
                        skyroads::CrashType::FuelOut;
                    input.hud.clock = 5;
                } else {
                    input.hud.crash =
                        skyroads::CrashType::None;
                    input.hud.clock = 9;
                }

                const skyroads::FaithfulFrameInput before = input;
                const skyroads::FaithfulFrameResult result =
                    skyroads::render_faithful_frame(
                        trek, assets, input);
                check(
                    result.palette ==
                        assets.palette(level.palette, world),
                    "full frame palette differs from asset assembly");
                check(
                    input.world == before.world &&
                        input.screen_x == before.screen_x &&
                        input.road_phase == before.road_phase &&
                        input.screen_z == before.screen_z &&
                        input.ship_frame == before.ship_frame &&
                        input.hud.track_position ==
                            before.hud.track_position &&
                        input.road.data == before.road.data &&
                        input.road.size == before.road.size,
                    "full frame renderer mutated semantic input");

                for (uint8_t pixel : result.pixels) {
                    frames.byte(pixel);
                }
                for (const auto& color : result.palette) {
                    palettes.byte(color.red);
                    palettes.byte(color.green);
                    palettes.byte(color.blue);
                }
                for (std::size_t pixel =
                         skyroads::kFaithfulDashboardY *
                             skyroads::kFaithfulWidth;
                     pixel != result.pixels.size(); ++pixel) {
                    dashboard.byte(result.pixels[pixel]);
                }
                frames.word(result.playfield.car_offset);
                frames.word(result.playfield.shadow_offset);

                check(
                    result.speed_divisions <
                        speed_seen.size() &&
                        result.oxygen_divisions <
                            oxygen_seen.size() &&
                        result.fuel_divisions <
                            fuel_seen.size() &&
                        result.distance_divisions <
                            distance_seen.size(),
                    "HUD division escaped its semantic range");
                speed_seen[result.speed_divisions] = true;
                oxygen_seen[result.oxygen_divisions] = true;
                fuel_seen[result.fuel_divisions] = true;
                distance_seen[result.distance_divisions] = true;
                adjust_seen[
                    input.hud.current_jump_adjusted != 0] = true;
                warning_seen[result.warning_lit] = true;

                if (input.all_screen) {
                    skyroads::FaithfulFrameInput other = input;
                    other.all_screen = false;
                    const skyroads::FaithfulFrameResult incremental =
                        skyroads::render_faithful_frame(
                            trek, assets, other);
                    check(
                        incremental.pixels == result.pixels &&
                            incremental.palette == result.palette,
                        "all_screen changed complete frame semantics");
                    ++allscreen_checks;
                }
                ++rendered_frames;
                rendered_pixels += result.pixels.size();
            }
            check(
                road == road_before,
                "full frame renderer mutated road bytes");
        }

        check(
            std::all_of(
                speed_seen.begin(), speed_seen.end(),
                [](bool value) { return value; }),
            "breadth did not cover every speed division");
        check(
            std::all_of(
                oxygen_seen.begin(), oxygen_seen.end(),
                [](bool value) { return value; }),
            "breadth did not cover every oxygen division");
        check(
            std::all_of(
                fuel_seen.begin(), fuel_seen.end(),
                [](bool value) { return value; }),
            "breadth did not cover every fuel division");
        check(
            std::all_of(
                distance_seen.begin(), distance_seen.end(),
                [](bool value) { return value; }),
            "breadth did not cover every distance division");
        check(adjust_seen[0] && adjust_seen[1],
              "breadth missed an adjust state");
        check(warning_seen[0] && warning_seen[1],
              "breadth missed a warning state");

        const skyroads::DecodedRoadLevel sample_level =
            roads.decode(1);
        const std::vector<uint8_t> sample_road =
            serialize_road(sample_level);
        skyroads::FaithfulFrameInput sample;
        sample.world = 0;
        sample.road_palette = sample_level.palette;
        sample.road = {
            sample_road.data(), sample_road.size(), 0,
        };
        sample.ship_frame = 14;
        sample.hud.road_length =
            static_cast<uint16_t>(sample_level.rows.size());
        sample.hud.track_position =
            skyroads::kGameplayStart + (UINT32_C(40) << 16);
        sample.hud.forward_velocity =
            skyroads::kMaximumForwardVelocity;
        const skyroads::FaithfulFrameResult baseline =
            skyroads::render_faithful_frame(
                trek, assets, sample);

        std::array<std::size_t, 8> sensitivities{};
        {
            skyroads::FaithfulFrameInput mutant = sample;
            mutant.hud.forward_velocity = 0;
            sensitivities[0] = difference_count(
                baseline.pixels,
                skyroads::render_faithful_frame(
                    trek, assets, mutant).pixels);
        }
        {
            skyroads::FaithfulFrameInput mutant = sample;
            mutant.hud.oxygen = 0;
            sensitivities[1] = difference_count(
                baseline.pixels,
                skyroads::render_faithful_frame(
                    trek, assets, mutant).pixels);
        }
        {
            skyroads::FaithfulFrameInput mutant = sample;
            mutant.hud.fuel = 0;
            sensitivities[2] = difference_count(
                baseline.pixels,
                skyroads::render_faithful_frame(
                    trek, assets, mutant).pixels);
        }
        {
            skyroads::FaithfulFrameInput mutant = sample;
            mutant.hud.track_position = skyroads::kGameplayStart;
            sensitivities[3] = difference_count(
                baseline.pixels,
                skyroads::render_faithful_frame(
                    trek, assets, mutant).pixels);
        }
        {
            skyroads::FaithfulFrameInput mutant = sample;
            mutant.hud.current_jump_adjusted = 1;
            sensitivities[4] = difference_count(
                baseline.pixels,
                skyroads::render_faithful_frame(
                    trek, assets, mutant).pixels);
        }
        {
            skyroads::FaithfulFrameInput mutant = sample;
            mutant.hud.crash = skyroads::CrashType::FuelOut;
            mutant.hud.clock = 5;
            sensitivities[5] = difference_count(
                baseline.pixels,
                skyroads::render_faithful_frame(
                    trek, assets, mutant).pixels);
        }
        {
            skyroads::FaithfulFrameInput mutant = sample;
            mutant.ship_frame = 15;
            sensitivities[6] = difference_count(
                baseline.pixels,
                skyroads::render_faithful_frame(
                    trek, assets, mutant).pixels);
        }
        {
            std::vector<uint8_t> mutant_road = sample_road;
            std::fill(
                mutant_road.begin(), mutant_road.end(),
                uint8_t{0});
            skyroads::FaithfulFrameInput mutant = sample;
            mutant.road = {
                mutant_road.data(), mutant_road.size(), 0,
            };
            sensitivities[7] = difference_count(
                baseline.pixels,
                skyroads::render_faithful_frame(
                    trek, assets, mutant).pixels);
        }
        for (std::size_t index = 0;
             index != sensitivities.size(); ++index) {
            check(
                sensitivities[index] != 0,
                "full frame mutation sensitivity " +
                    std::to_string(index) + " is zero");
        }

        {
            skyroads::FaithfulFrameInput mutant = sample;
            mutant.road_palette[0].red ^= 1u;
            const skyroads::FaithfulFrameResult changed =
                skyroads::render_faithful_frame(
                    trek, assets, mutant);
            check(
                palette_difference_count(
                    baseline.palette, changed.palette) == 1,
                "road palette mutation was not isolated");
        }

        expect_failure(
            [&] {
                skyroads::FaithfulFrameInput invalid = sample;
                invalid.world = 10;
                (void)skyroads::render_faithful_frame(
                    trek, assets, invalid);
            },
            "world index");
        expect_failure(
            [&] {
                skyroads::FaithfulFrameInput invalid = sample;
                invalid.ship_frame = 77;
                (void)skyroads::render_faithful_frame(
                    trek, assets, invalid);
            },
            "ship index");
        expect_failure(
            [&] {
                skyroads::FaithfulFrameInput invalid = sample;
                invalid.hud.road_length = 3;
                (void)skyroads::render_faithful_frame(
                    trek, assets, invalid);
            },
            "road length");

        std::cout
            << "PASS faithful-frame "
            << "levels=" << roads.level_count()
            << " worlds=10 phases=8"
            << " frames=" << rendered_frames
            << " pixels=" << rendered_pixels
            << " allscreen_checks=" << allscreen_checks
            << " frame_digest=" << frames.hex()
            << " dashboard_digest=" << dashboard.hex()
            << " palette_digest=" << palettes.hex()
            << " mutation_pixels=";
        for (std::size_t index = 0;
             index != sensitivities.size(); ++index) {
            if (index != 0) std::cout << ",";
            std::cout << sensitivities[index];
        }
        std::cout
            << " negative_cases=3 detached=yes\n";
    } catch (const std::exception& error) {
        std::cerr
            << "faithful-frame test error: "
            << error.what() << "\n";
        return 1;
    }
    return 0;
}
