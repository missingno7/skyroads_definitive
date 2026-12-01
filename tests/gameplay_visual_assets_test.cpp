#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "gameplay_visual_assets.hpp"

namespace {

class Fnv1a64 {
public:
    void byte(uint8_t value) {
        value_ ^= value;
        value_ *= UINT64_C(1099511628211);
    }
    void u64(uint64_t value) {
        for (unsigned shift = 0; shift != 64; shift += 8) {
            byte(static_cast<uint8_t>(value >> shift));
        }
    }
    uint64_t value() const { return value_; }
    std::string hex() const {
        std::ostringstream output;
        output << std::hex << std::setfill('0')
               << std::setw(16) << value_;
        return output.str();
    }

private:
    uint64_t value_ = UINT64_C(14695981039346656037);
};

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + path);
    input.seekg(0, std::ios::end);
    const std::streamoff length = input.tellg();
    if (length < 0) throw std::runtime_error("cannot size " + path);
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(length));
    if (!bytes.empty()) {
        input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!input) throw std::runtime_error("cannot read " + path);
    return bytes;
}

skyroads::GameplayVisualAssets load_assets(
    const std::string& root) {
    std::array<
        skyroads::PictureArchive,
        skyroads::kGameplayWorldCount> worlds;
    for (std::size_t index = 0; index < worlds.size(); ++index) {
        worlds[index] = skyroads::decode_picture_archive(
            read_file(
                root + "/WORLD" + std::to_string(index) + ".LZS"));
    }
    return skyroads::GameplayVisualAssets::create(
        skyroads::decode_picture_archive(
            read_file(root + "/CARS.LZS")),
        skyroads::decode_picture_archive(
            read_file(root + "/DASHBRD.LZS")),
        std::move(worlds),
        skyroads::decode_hud_segment_archive(
            read_file(root + "/SPEED.DAT"), 34),
        skyroads::decode_hud_segment_archive(
            read_file(root + "/OXY_DISP.DAT"), 10),
        skyroads::decode_hud_segment_archive(
            read_file(root + "/FUL_DISP.DAT"), 10));
}

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename Function>
void require_out_of_range(
    Function function, const std::string& label) {
    try {
        function();
    } catch (const std::out_of_range&) {
        return;
    }
    throw std::runtime_error(label + " did not reject its index");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr
            << "usage: gameplay_visual_assets_test <asset-directory>\n";
        return 2;
    }
    try {
        const std::string root = argv[1];
        skyroads::GameplayVisualAssets visuals =
            load_assets(root);
        const skyroads::RoadsArchive roads =
            skyroads::RoadsArchive::parse(
                read_file(root + "/ROADS.LZS"));
        require(
            roads.level_count() == 31,
            "ROADS archive entry count differs");

        Fnv1a64 backgrounds;
        backgrounds.u64(skyroads::kGameplayWorldCount);
        for (std::size_t world = 0;
             world < skyroads::kGameplayWorldCount; ++world) {
            const skyroads::IndexedFrame frame =
                visuals.base_frame(world);
            for (uint8_t pixel : frame) backgrounds.byte(pixel);
            // Local dashboard value 50 deliberately touches background slot
            // 142 after the target's +92 rebasing.
            require(
                std::find(
                    frame.begin() + 129u * 320u,
                    frame.end(),
                    skyroads::kBackgroundPaletteBase) !=
                    frame.end(),
                "composed dashboard never selected palette slot 142");
        }

        Fnv1a64 palettes;
        palettes.u64(roads.level_count());
        for (std::size_t level_index = 0;
             level_index < roads.level_count(); ++level_index) {
            const skyroads::DecodedRoadLevel level =
                roads.decode(level_index);
            const std::size_t playable =
                level_index == 0 ? 0 : level_index - 1;
            const std::size_t world =
                std::min<std::size_t>(
                    playable / 3,
                    skyroads::kGameplayWorldCount - 1);
            const skyroads::GameplayPalette palette =
                visuals.palette(level.palette, world);
            for (const auto& color : palette) {
                require(
                    color.red <= 63 &&
                        color.green <= 63 &&
                        color.blue <= 63,
                    "assembled palette has a non-VGA component");
                palettes.byte(color.red);
                palettes.byte(color.green);
                palettes.byte(color.blue);
            }
        }

        Fnv1a64 ships;
        ships.u64(skyroads::kShipFrameCount);
        for (std::size_t index = 0;
             index < skyroads::kShipFrameCount; ++index) {
            const skyroads::IndexedShipFrame ship =
                visuals.ship_frame(index);
            const auto raster = visuals.ship_raster(index);
            for (uint8_t pixel : ship.pixels) {
                require(
                    pixel == 0 ||
                        (pixel >= skyroads::kCarPaletteBase &&
                         pixel < skyroads::kDashboardPaletteBase),
                    "ship pixel escaped its palette band");
                ships.byte(pixel);
            }
            for (std::size_t column = 0;
                 column < skyroads::kShipRasterWidth; ++column) {
                for (std::size_t row = 0;
                     row < skyroads::kShipRasterHeight; ++row) {
                    require(
                        raster[row * skyroads::kShipRasterWidth + column] ==
                            ship.pixels[
                                column *
                                    skyroads::kShipRasterHeight + row],
                        "native ship raster transposition differs");
                }
            }
        }

        Fnv1a64 hud;
        skyroads::IndexedFrame dashboard = visuals.base_frame(0);
        {
            skyroads::IndexedFrame one =
                visuals.base_frame(0);
            visuals.paint_speed(one, 0, true);
            const skyroads::HudSegment& segment =
                visuals.speed().segments[0];
            for (std::size_t row = 0;
                 row < segment.height; ++row) {
                for (std::size_t column = 0;
                     column < segment.width; ++column) {
                    const uint8_t mask =
                        segment.mask[
                            row * segment.width + column];
                    if (mask == 0) continue;
                    const uint8_t expected =
                        static_cast<uint8_t>(
                            skyroads::kDashboardPaletteBase +
                            (mask == 1 ? 2 : 3));
                    require(
                        one[
                            segment.destination_offset +
                            row * skyroads::kFaithfulWidth +
                            column] == expected,
                        "HUD segment did not use framebuffer pitch");
                }
            }
        }
        for (std::size_t index = 0; index < 34; ++index) {
            visuals.paint_speed(dashboard, index, false);
            visuals.paint_speed(dashboard, index, true);
        }
        for (std::size_t index = 0; index < 10; ++index) {
            visuals.paint_oxygen(dashboard, index, false);
            visuals.paint_oxygen(dashboard, index, true);
            visuals.paint_fuel(dashboard, index, false);
            visuals.paint_fuel(dashboard, index, true);
        }
        for (uint8_t pixel : dashboard) hud.byte(pixel);

        require_out_of_range(
            [&] { (void)visuals.base_frame(10); },
            "world");
        require_out_of_range(
            [&] { (void)visuals.ship_frame(77); },
            "ship");
        require_out_of_range(
            [&] { (void)visuals.ship_raster(77); },
            "ship raster");
        require_out_of_range(
            [&] { visuals.paint_speed(dashboard, 34, true); },
            "speed");
        require_out_of_range(
            [&] { visuals.paint_oxygen(dashboard, 10, true); },
            "oxygen");
        require_out_of_range(
            [&] { visuals.paint_fuel(dashboard, 10, true); },
            "fuel");
        require(
            backgrounds.value() == UINT64_C(0x1cacb6b2ef2975cf),
            "composed background digest differs");
        require(
            palettes.value() == UINT64_C(0x067548a06cc1c0f9),
            "assembled palette digest differs");
        require(
            ships.value() == UINT64_C(0xfeee6817bc6fe21a),
            "ship-frame digest differs");
        require(
            hud.value() == UINT64_C(0xe9e32faac95118b7),
            "painted HUD digest differs: " + hud.hex());

        std::cout
            << "PASS gameplay-visual-assets "
            << "worlds=10 backgrounds=" << backgrounds.hex()
            << " palettes=" << palettes.hex()
            << " ships=77/" << ships.hex()
            << " hud=" << hud.hex()
            << " negative_cases=6 detached=yes\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "gameplay_visual_assets_test: "
                  << error.what() << '\n';
        return 1;
    }
}
