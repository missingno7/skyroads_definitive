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

#include "faithful_video.hpp"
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

std::vector<uint8_t> serialize_road(
    const skyroads::DecodedRoadLevel& level) {
    std::vector<uint8_t> bytes;
    bytes.reserve(level.decoded_byte_count());
    for (const skyroads::RoadRow& row : level.rows) {
        for (uint16_t word : row) {
            bytes.push_back(static_cast<uint8_t>(word));
            bytes.push_back(static_cast<uint8_t>(word >> 8));
        }
    }
    return bytes;
}

std::vector<uint8_t> car_pose(
    const skyroads::PictureArchive& cars, std::size_t index) {
    constexpr std::size_t kStoredPoseBytes = 24u * 30u;
    check(
        cars.pictures.size() == 1,
        "CARS must contain one picture");
    check(
        cars.pictures[0].pixels.size() ==
            77u * kStoredPoseBytes,
        "CARS pose sheet size differs");
    check(index < 77, "CARS pose index is out of range");
    const std::size_t begin = index * kStoredPoseBytes;
    std::vector<uint8_t> pose(
        cars.pictures[0].pixels.begin() +
            static_cast<std::ptrdiff_t>(begin),
        cars.pictures[0].pixels.begin() +
            static_cast<std::ptrdiff_t>(
                begin + skyroads::kFaithfulCarBytes));
    for (uint8_t& pixel : pose) {
        if (pixel != 0) pixel = static_cast<uint8_t>(pixel + 72u);
    }
    return pose;
}

std::vector<uint8_t> background(unsigned seed) {
    std::vector<uint8_t> pixels(
        skyroads::kFaithfulVideoBytes);
    uint32_t state = seed ^ 0xA5C3E271u;
    for (uint8_t& pixel : pixels) {
        state = state * 1664525u + 1013904223u;
        pixel = static_cast<uint8_t>(142u + state % 114u);
    }
    return pixels;
}

skyroads::FaithfulVideoResult render(
    const skyroads::TrekArchive& trek,
    const std::vector<uint8_t>& road,
    const std::vector<uint8_t>& base,
    const std::vector<uint8_t>& car,
    uint16_t x, uint16_t y, uint16_t z,
    uint16_t shadow_height, bool all_screen) {
    return skyroads::render_faithful_video(
        trek,
        {
            x,
            y,
            z,
            shadow_height,
            all_screen,
            base.data(),
            base.size(),
            {road.data(), road.size(), 0},
            car.data(),
            car.size(),
        });
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr
            << "usage: faithful_video_test "
            << "TREKDAT.LZS ROADS.LZS CARS.LZS\n";
        return 2;
    }

    try {
        const skyroads::TrekArchive trek =
            skyroads::TrekArchive::parse(read_file(argv[1]));
        const skyroads::RoadsArchive roads =
            skyroads::RoadsArchive::parse(read_file(argv[2]));
        const skyroads::PictureArchive cars =
            skyroads::decode_picture_archive(read_file(argv[3]));

        // Every release's projection ends on VgaBuf's last line with
        // trek.asm's LINE0 = 32 and no ship raise (the 1992 beta: 12, 20).
        check(trek.lowest_span_row() == 105 &&
                  skyroads::faithful_video_line0(trek) ==
                      skyroads::kFaithfulVideoLine0 &&
                  skyroads::faithful_ship_raise(trek) == 0,
              "release TREKDAT places the road at LINE0 32");

        Fnv1a64 frames;
        Fnv1a64 masks;
        std::size_t rendered_pixels = 0;
        std::size_t owned_ship_pixels = 0;
        std::size_t allscreen_checks = 0;

        for (std::size_t level_index = 0;
             level_index < roads.level_count(); ++level_index) {
            const skyroads::DecodedRoadLevel level =
                roads.decode(level_index);
            const std::vector<uint8_t> road =
                serialize_road(level);
            const std::vector<uint8_t> base =
                background(
                    static_cast<unsigned>(level_index + 1u));
            const std::vector<uint8_t> car =
                car_pose(cars, (level_index * 19u) % 77u);
            const std::vector<uint8_t> road_before = road;
            const std::vector<uint8_t> base_before = base;
            const std::vector<uint8_t> car_before = car;

            for (unsigned phase = 0; phase != 8; ++phase) {
                const std::size_t maximum_row =
                    level.rows.size() > 20
                        ? level.rows.size() - 8
                        : 12;
                const std::size_t row =
                    std::min<std::size_t>(
                        12u +
                            (level_index * 7u + phase * 3u) %
                                std::max<std::size_t>(
                                    maximum_row - 11u, 1u),
                        maximum_row);
                const uint16_t y = static_cast<uint16_t>(
                    row * 8u + phase);
                const skyroads::FaithfulVideoResult result =
                    render(
                        trek, road, base, car,
                        static_cast<uint16_t>(
                            128u +
                            (level_index * 23u + phase * 17u) %
                                260u),
                        y,
                        static_cast<uint16_t>(
                            54u +
                            (level_index * 3u + phase * 5u) %
                                58u),
                        static_cast<uint16_t>(
                            ((level_index + phase) % 6u) * 5u),
                        false);

                for (uint8_t pixel : result.pixels) {
                    frames.byte(pixel);
                }
                for (uint8_t mask : result.car_mask) {
                    check(mask <= 2, "car mask escaped 0/1/2");
                    masks.byte(mask);
                    if (mask == 2) ++owned_ship_pixels;
                }
                frames.word(result.car_offset);
                frames.word(result.shadow_offset);
                rendered_pixels += result.pixels.size();

                if (phase == (level_index & 7u)) {
                    const skyroads::FaithfulVideoResult full =
                        render(
                            trek, road, base, car,
                            static_cast<uint16_t>(
                                128u +
                                (level_index * 23u +
                                 phase * 17u) %
                                    260u),
                            y,
                            static_cast<uint16_t>(
                                54u +
                                (level_index * 3u +
                                 phase * 5u) %
                                    58u),
                            static_cast<uint16_t>(
                                ((level_index + phase) % 6u) *
                                5u),
                            true);
                    check(
                        full.pixels == result.pixels &&
                            full.car_mask == result.car_mask,
                        "allscreen changed semantic frame output");
                    ++allscreen_checks;
                }
            }

            check(
                road == road_before &&
                    base == base_before &&
                    car == car_before,
                "renderer mutated an input buffer");
        }

        const skyroads::DecodedRoadLevel sample_level =
            roads.decode(1);
        const std::vector<uint8_t> sample_road =
            serialize_road(sample_level);
        const std::vector<uint8_t> sample_base = background(99);
        const std::vector<uint8_t> sample_car = car_pose(cars, 3);
        const skyroads::FaithfulVideoInput valid{
            256,
            96,
            80,
            0,
            true,
            sample_base.data(),
            sample_base.size(),
            {
                sample_road.data(),
                sample_road.size(),
                0,
            },
            sample_car.data(),
            sample_car.size(),
        };

        // trek.asm:vgashd has a dedicated wall-shadow remap:
        // WALLROOFCOL (61) -> WALLRIGHTCOL (64).  Keep this explicit because
        // a broad frame digest previously hid an incorrect 61 -> 63 mapping.
        skyroads::FaithfulVideoResult wall_shadow;
        wall_shadow.pixels.fill(61);
        std::array<uint8_t, skyroads::kFaithfulCarBytes> empty_car{};
        skyroads::FaithfulVideoInput wall_shadow_input = valid;
        wall_shadow_input.x = 256;
        wall_shadow_input.z = 80;
        wall_shadow_input.shadow_height = 0;
        wall_shadow_input.car = empty_car.data();
        wall_shadow_input.car_size = empty_car.size();
        skyroads::faithful_video_detail::paint_car_and_shadow(
            wall_shadow, wall_shadow_input);
        std::size_t wall_shadow_pixels = 0;
        for (std::size_t row = 0;
             row < skyroads::kFaithfulShadowHeight; ++row) {
            for (std::size_t column = 0;
                 column < skyroads::kFaithfulCarWidth; ++column) {
                const std::size_t mask_index =
                    (skyroads::kFaithfulCarHeight + row) *
                        skyroads::kFaithfulCarWidth +
                    column;
                if (wall_shadow.car_mask[mask_index] != 2u) {
                    continue;
                }
                const std::size_t pixel =
                    static_cast<uint16_t>(
                        wall_shadow.shadow_offset +
                        row * skyroads::kFaithfulVideoWidth +
                        column);
                check(
                    wall_shadow.pixels[pixel] == 64u,
                    "wall-roof shadow did not map 61 to 64");
                ++wall_shadow_pixels;
            }
        }
        check(
            wall_shadow_pixels != 0,
            "wall-roof shadow regression drew no pixels");

        skyroads::FaithfulVideoInput invalid = valid;
        invalid.background_size =
            skyroads::kFaithfulVideoBytes - 1;
        expect_failure(
            [&] {
                (void)skyroads::render_faithful_video(
                    trek, invalid);
            },
            "background");
        invalid = valid;
        invalid.car_size = skyroads::kFaithfulCarBytes - 1;
        expect_failure(
            [&] {
                (void)skyroads::render_faithful_video(
                    trek, invalid);
            },
            "car");
        invalid = valid;
        invalid.road.data = nullptr;
        expect_failure(
            [&] {
                (void)skyroads::render_faithful_video(
                    trek, invalid);
            },
            "road pointer");

        check(
            roads.level_count() == 31,
            "renderer breadth did not cover all 31 levels");
        check(
            allscreen_checks == roads.level_count(),
            "allscreen invariance count differs");
        check(
            owned_ship_pixels != 0,
            "breadth corpus never drew ship/shadow pixels");

        // Filled after the first deterministic breadth run.  These aggregate
        // hashes lock all 31 levels, all eight phases, drawing order, ship
        // occlusion, shadows, and target 16-bit offsets.
        constexpr uint64_t kExpectedFrameDigest =
            UINT64_C(0xA538C7E30F6A8C84);
        constexpr uint64_t kExpectedMaskDigest =
            UINT64_C(0x9227372B34944BEB);
        check(
            frames.value == kExpectedFrameDigest,
            "frame corpus digest differs");
        check(
            masks.value == kExpectedMaskDigest,
            "mask corpus digest differs");

        std::cout
            << "PASS faithful-video "
            << "levels=" << roads.level_count()
            << " phases=8 frames="
            << roads.level_count() * 8u
            << " pixels=" << rendered_pixels
            << " owned_ship_pixels=" << owned_ship_pixels
            << " allscreen_checks=" << allscreen_checks
            << " frame_digest=" << frames.hex()
            << " mask_digest=" << masks.hex()
            << " detached=yes\n";
    } catch (const std::exception& error) {
        std::cerr
            << "faithful-video test error: "
            << error.what() << "\n";
        return 1;
    }
    return 0;
}
