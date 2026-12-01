#include "gameplay_scene.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + path);
    input.seekg(0, std::ios::end);
    const std::streamoff end = input.tellg();
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(end));
    input.read(
        reinterpret_cast<char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    if (!input) throw std::runtime_error("cannot read " + path);
    return bytes;
}

class Digest {
public:
    void byte(uint8_t value) {
        value_ ^= value;
        value_ *= UINT64_C(1099511628211);
    }

    void word(uint16_t value) {
        byte(static_cast<uint8_t>(value));
        byte(static_cast<uint8_t>(value >> 8));
    }

    void dword(uint32_t value) {
        word(static_cast<uint16_t>(value));
        word(static_cast<uint16_t>(value >> 16));
    }

    void qword(uint64_t value) {
        dword(static_cast<uint32_t>(value));
        dword(static_cast<uint32_t>(value >> 32));
    }

    uint64_t value() const {
        return value_;
    }

private:
    uint64_t value_ = UINT64_C(14695981039346656037);
};

template <typename Function>
void expect_failure(Function&& function, const char* label) {
    bool failed = false;
    try {
        function();
    } catch (const std::exception&) {
        failed = true;
    }
    if (!failed) {
        throw std::runtime_error(
            std::string("negative case passed: ") + label);
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: gameplay_scene_test ROADS.LZS\n";
        return 2;
    }
    try {
        const skyroads::RoadsArchive roads =
            skyroads::RoadsArchive::parse(read_file(argv[1]));
        if (roads.level_count() != 31) {
            throw std::runtime_error("road archive count differs");
        }

        std::array<std::size_t, 6> vocabulary{};
        std::size_t cells = 0;
        Digest digest;
        std::shared_ptr<const skyroads::DecodedLevelGeometry> first;
        skyroads::DecodedRoadLevel first_level;
        for (std::size_t playable = 0;
             playable < skyroads::kPlayableLevelCount;
             ++playable) {
            const skyroads::DecodedRoadLevel level =
                roads.decode(
                    skyroads::road_archive_index_for_playable(playable));
            const auto geometry =
                skyroads::DecodedLevelGeometry::decode(level, playable);
            if (!first) {
                first = geometry;
                first_level = level;
            }
            if (geometry->rows() != level.rows.size() ||
                geometry->cells().size() !=
                    level.rows.size() * skyroads::kRoadLanes) {
                throw std::runtime_error(
                    "decoded scene geometry shape differs");
            }
            for (const auto& cell : geometry->cells()) {
                const uint64_t expected_id =
                    (static_cast<uint64_t>(playable) << 48) |
                    (static_cast<uint64_t>(cell.row) << 3) |
                    cell.lane;
                if (cell.stable_id != expected_id) {
                    throw std::runtime_error(
                        "scene stable identity differs");
                }
                digest.qword(cell.stable_id);
                digest.word(cell.raw);
                digest.byte(
                    static_cast<uint8_t>(cell.structure));
                digest.byte(cell.material.deck);
                digest.byte(cell.material.exposed_side);
                digest.byte(cell.material.exposed_front);
                digest.byte(cell.material.raised_roof);
                digest.byte(cell.material.raised_side);
                digest.byte(cell.material.raised_front);
                digest.byte(cell.material.interior);
            }
            for (std::size_t index = 0;
                 index < vocabulary.size(); ++index) {
                vocabulary[index] += geometry->vocabulary()[index];
            }
            cells += geometry->cells().size();
        }
        for (std::size_t count : vocabulary) {
            if (count == 0) {
                throw std::runtime_error(
                    "road structure vocabulary is incomplete");
            }
        }

        skyroads::GameplayPalette palette{};
        for (std::size_t index = 0; index < palette.size(); ++index) {
            palette[index] = {
                static_cast<uint8_t>(index & 63u),
                static_cast<uint8_t>((index * 3u) & 63u),
                static_cast<uint8_t>((index * 5u) & 63u),
            };
        }
        const skyroads::GameplayConfig config{
            static_cast<uint16_t>(first_level.rows.size()),
            first_level.config.gravity,
            first_level.config.oxygen_time,
            first_level.config.fuel_distance,
            true,
        };
        const skyroads::GameplaySceneBuilder builder(
            first, palette, config);
        skyroads::GameplayState previous_state =
            skyroads::initial_gameplay_state(config);
        skyroads::GameplayPersistent previous_persistent{};
        previous_state.position = {
            UINT32_C(3) << 16,
            UINT16_C(0x8000),
            skyroads::kGameplayGround,
        };
        previous_state.forward_velocity = 1000;
        const auto state_before = previous_state;
        const auto persistent_before = previous_persistent;
        const skyroads::GameplayScene previous =
            builder.build(previous_state, previous_persistent, 7);
        if (std::memcmp(
                &state_before, &previous_state,
                sizeof(previous_state)) != 0 ||
            std::memcmp(
                &persistent_before, &previous_persistent,
                sizeof(previous_persistent)) != 0) {
            throw std::runtime_error(
                "scene construction mutated gameplay");
        }

        skyroads::GameplayState current_state = previous_state;
        current_state.position.x += UINT32_C(0x8000);
        current_state.position.y += UINT16_C(0x0B80);
        current_state.position.z += UINT16_C(0x1700);
        current_state.forward_velocity = 3000;
        current_state.steering_angle = -8;
        current_state.vertical_velocity = 64;
        current_state.fuel = 12345;
        current_state.oxygen = 23456;
        current_state.clock = 8;
        current_state.crash = skyroads::CrashType::FuelOut;
        skyroads::GameplayPersistent current_persistent =
            previous_persistent;
        current_persistent.on_ground = 0;
        const skyroads::GameplayScene current = builder.build(
            current_state,
            current_persistent,
            8,
            {32768, 1, true});

        const skyroads::InterpolatedGameplayScene midpoint =
            skyroads::interpolate_gameplay_scene(
                previous, current, 0.5);
        if (midpoint.geometry.get() != first.get() ||
            std::abs(midpoint.forward_row - 3.25) > 1e-12 ||
            std::abs(
                midpoint.cross_lane -
                (previous.camera().lane() +
                 current.camera().lane()) / 2.0) > 1e-12 ||
            std::abs(
                midpoint.height -
                (previous.camera().height() +
                 current.camera().height()) / 2.0) > 1e-12 ||
            midpoint.discrete_ship.crash !=
                skyroads::CrashType::FuelOut ||
            midpoint.hud.fuel != 12345 ||
            !midpoint.hud.warning_blink ||
            midpoint.previous_tick != 7 ||
            midpoint.current_tick != 8 ||
            midpoint.alpha != 0.5) {
            throw std::runtime_error(
                "scene interpolation policy differs");
        }

        const auto clamped_low =
            skyroads::interpolate_gameplay_scene(
                previous, current, -4.0);
        const auto clamped_high =
            skyroads::interpolate_gameplay_scene(
                previous, current, 4.0);
        if (clamped_low.alpha != 0.0 ||
            clamped_high.alpha != 1.0 ||
            clamped_low.forward_row != previous.camera().row() ||
            clamped_high.forward_row != current.camera().row()) {
            throw std::runtime_error(
                "scene interpolation clamp differs");
        }

        expect_failure(
            [&] {
                skyroads::DecodedRoadLevel invalid = first_level;
                invalid.rows[0][0] = UINT16_C(0xF800);
                (void)skyroads::DecodedLevelGeometry::decode(
                    invalid, 0);
            },
            "undefined road bits");
        expect_failure(
            [&] {
                skyroads::DecodedRoadLevel empty = first_level;
                empty.rows.clear();
                (void)skyroads::DecodedLevelGeometry::decode(
                    empty, 0);
            },
            "empty geometry");
        expect_failure(
            [&] {
                (void)skyroads::DecodedLevelGeometry::decode(
                    first_level, skyroads::kPlayableLevelCount);
            },
            "level range");
        expect_failure(
            [&] {
                const auto other =
                    skyroads::DecodedLevelGeometry::decode(
                        roads.decode(2), 1);
                const skyroads::GameplaySceneBuilder other_builder(
                    other, palette, config);
                const auto other_scene = other_builder.build(
                    current_state, current_persistent, 8);
                (void)skyroads::interpolate_gameplay_scene(
                    previous, other_scene, 0.5);
            },
            "cross-level interpolation");
        expect_failure(
            [&] {
                (void)skyroads::interpolate_gameplay_scene(
                    previous,
                    current,
                    std::numeric_limits<double>::quiet_NaN());
            },
            "non-finite interpolation");

        std::cout
            << "PASS gameplay-scene"
            << " levels=30"
            << " cells=" << cells
            << " vocabulary="
            << vocabulary[0] << ","
            << vocabulary[1] << ","
            << vocabulary[2] << ","
            << vocabulary[3] << ","
            << vocabulary[4] << ","
            << vocabulary[5]
            << " geometry_digest="
            << std::hex << digest.value() << std::dec
            << " midpoint=3.25"
            << " read_only=yes"
            << " negative_cases=5"
            << " detached=yes\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr
            << "FAIL gameplay-scene: "
            << error.what() << "\n";
        return 1;
    }
}
