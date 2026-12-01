// Immutable semantic presentation snapshots for the detached SkyRoads port.
//
// Gameplay owns GameplayState.  This layer copies only named values and
// references immutable, decoded level geometry.  It contains no guest
// addresses, registers, hooks, generated continuations, platform objects, or
// graphics handles.
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#include "gameplay_core.hpp"
#include "gameplay_session.hpp"
#include "gameplay_visual_assets.hpp"
#include "roads_archive.hpp"

namespace skyroads {

inline constexpr double kSceneForwardUnitsPerRow = 65536.0;
inline constexpr double kSceneCrossUnitsPerLane =
    static_cast<double>(kCrossPerLane * kCrossUnit);
inline constexpr double kSceneCrossOrigin =
    static_cast<double>(kCrossOrigin * kCrossUnit);
inline constexpr double kSceneHeightUnitsPerLane =
    kSceneCrossUnitsPerLane;

enum class RoadStructure : uint8_t {
    Deck = 0,
    Tube = 1,
    HalfBlock = 2,
    HalfTunnel = 3,
    FullBlock = 4,
    FullTunnel = 5,
};

enum class RoadFaceRole : uint8_t {
    Deck,
    ExposedSide,
    ExposedFront,
    RaisedRoof,
    RaisedSide,
    RaisedFront,
    Interior,
};

struct RoadMaterialIdentity {
    uint8_t deck = 0;
    uint8_t exposed_side = 0;
    uint8_t exposed_front = 0;
    uint8_t raised_roof = 0;
    uint8_t raised_side = 0;
    uint8_t raised_front = 0;
    uint8_t interior = 0;

    constexpr uint8_t for_role(RoadFaceRole role) const {
        switch (role) {
        case RoadFaceRole::Deck:
            return deck;
        case RoadFaceRole::ExposedSide:
            return exposed_side;
        case RoadFaceRole::ExposedFront:
            return exposed_front;
        case RoadFaceRole::RaisedRoof:
            return raised_roof;
        case RoadFaceRole::RaisedSide:
            return raised_side;
        case RoadFaceRole::RaisedFront:
            return raised_front;
        case RoadFaceRole::Interior:
            return interior;
        }
        return 0;
    }
};

struct RoadCellGeometry {
    uint64_t stable_id = 0;
    uint32_t row = 0;
    uint8_t lane = 0;
    uint16_t raw = 0;
    RoadStructure structure = RoadStructure::Deck;
    RoadMaterialIdentity material{};

    constexpr bool has_deck() const {
        return (raw & UINT16_C(0x000F)) != 0;
    }

    constexpr bool has_structure() const {
        return ((raw >> 8) & UINT16_C(0x000F)) != 0;
    }
};

class DecodedLevelGeometry {
public:
    static std::shared_ptr<const DecodedLevelGeometry> decode(
        const DecodedRoadLevel& level,
        std::size_t playable_level) {
        if (playable_level >= kPlayableLevelCount) {
            throw std::out_of_range(
                "scene playable level is out of range");
        }
        if (level.rows.empty()) {
            throw std::invalid_argument(
                "scene level contains no road rows");
        }

        std::vector<RoadCellGeometry> cells;
        cells.reserve(level.rows.size() * kRoadLanes);
        std::array<std::size_t, 6> vocabulary{};
        for (std::size_t row = 0; row < level.rows.size(); ++row) {
            for (std::size_t lane = 0; lane < kRoadLanes; ++lane) {
                const uint16_t raw = level.rows[row][lane];
                if ((raw & UINT16_C(0xF800)) != 0) {
                    throw std::invalid_argument(
                        "scene road word uses undefined bits");
                }
                const uint8_t selector =
                    static_cast<uint8_t>((raw >> 8) & 0x0F);
                if (selector > 5) {
                    throw std::invalid_argument(
                        "scene road structure selector is invalid");
                }
                const uint8_t deck =
                    static_cast<uint8_t>(raw & 0x0F);
                const uint8_t explicit_roof =
                    static_cast<uint8_t>((raw >> 4) & 0x0F);
                const RoadStructure structure =
                    static_cast<RoadStructure>(selector);
                const uint8_t interior =
                    structure == RoadStructure::Tube ? 67 : 65;
                const uint64_t stable_id =
                    (static_cast<uint64_t>(playable_level) << 48) |
                    (static_cast<uint64_t>(row) << 3) |
                    static_cast<uint64_t>(lane);
                cells.push_back({
                    stable_id,
                    static_cast<uint32_t>(row),
                    static_cast<uint8_t>(lane),
                    raw,
                    structure,
                    {
                        deck,
                        static_cast<uint8_t>(deck == 0 ? 0 : deck + 30),
                        static_cast<uint8_t>(deck == 0 ? 0 : deck + 15),
                        static_cast<uint8_t>(
                            explicit_roof == 0 ? 61 : explicit_roof),
                        // Identity metadata only (hashed into the mesh id).
                        // The rendered wall faces use explicit selectors in
                        // product_scene_mesh.cpp, measured from TREKDAT:
                        // front = 62, side = 63 (left) / 64 (right).
                        62,
                        64,
                        interior,
                    },
                });
                if (raw != 0) {
                    ++vocabulary[selector];
                }
            }
        }
        return std::shared_ptr<const DecodedLevelGeometry>(
            new DecodedLevelGeometry(
                playable_level,
                level.archive_index,
                level.rows.size(),
                std::move(cells),
                vocabulary));
    }

    std::size_t playable_level() const {
        return playable_level_;
    }

    std::size_t archive_index() const {
        return archive_index_;
    }

    std::size_t rows() const {
        return rows_;
    }

    const std::vector<RoadCellGeometry>& cells() const {
        return cells_;
    }

    const RoadCellGeometry& at(
        std::size_t row, std::size_t lane) const {
        if (row >= rows_ || lane >= kRoadLanes) {
            throw std::out_of_range(
                "scene road cell is out of range");
        }
        return cells_[row * kRoadLanes + lane];
    }

    const std::array<std::size_t, 6>& vocabulary() const {
        return vocabulary_;
    }

private:
    DecodedLevelGeometry(
        std::size_t playable_level,
        std::size_t archive_index,
        std::size_t rows,
        std::vector<RoadCellGeometry> cells,
        std::array<std::size_t, 6> vocabulary)
        : playable_level_(playable_level),
          archive_index_(archive_index),
          rows_(rows),
          cells_(std::move(cells)),
          vocabulary_(vocabulary) {}

    std::size_t playable_level_ = 0;
    std::size_t archive_index_ = 0;
    std::size_t rows_ = 0;
    std::vector<RoadCellGeometry> cells_;
    std::array<std::size_t, 6> vocabulary_{};
};

struct SceneCamera {
    uint32_t forward_fixed = 0;
    uint16_t cross_fixed = 0;
    uint16_t height_fixed = 0;

    double row() const {
        return static_cast<double>(forward_fixed) /
            kSceneForwardUnitsPerRow;
    }

    double lane() const {
        return (
            static_cast<double>(cross_fixed) -
            kSceneCrossOrigin) / kSceneCrossUnitsPerLane;
    }

    double height() const {
        return static_cast<double>(height_fixed) /
            kSceneHeightUnitsPerLane;
    }

    uint8_t faithful_phase() const {
        return static_cast<uint8_t>((forward_fixed >> 13) & 7u);
    }
};

struct SceneShip {
    uint32_t forward_fixed = 0;
    uint16_t cross_fixed = 0;
    uint16_t height_fixed = 0;
    int32_t forward_velocity = 0;
    int16_t steering_angle = 0;
    int16_t vertical_velocity = 0;
    uint16_t burning_time = 0;
    CrashType crash = CrashType::None;
    bool on_ground = false;
};

struct SceneHud {
    uint16_t fuel = 0;
    uint16_t oxygen = 0;
    uint16_t speed = 0;
    uint16_t distance = 0;
    uint16_t gravity = 0;
    bool jump_adjustment_enabled = false;
    bool current_jump_adjusted = false;
    bool warning_blink = false;
};

struct SceneTransition {
    // 0 is black and 65535 is the level palette at full intensity.
    uint16_t palette_intensity = UINT16_MAX;
    uint16_t visible_page = 0;
    bool paused = false;
};

class GameplayScene {
public:
    const std::shared_ptr<const DecodedLevelGeometry>& geometry() const {
        return geometry_;
    }

    const GameplayPalette& palette() const {
        return palette_;
    }

    const SceneCamera& camera() const {
        return camera_;
    }

    const SceneShip& ship() const {
        return ship_;
    }

    const SceneHud& hud() const {
        return hud_;
    }

    const SceneTransition& transition() const {
        return transition_;
    }

    uint64_t simulation_tick() const {
        return simulation_tick_;
    }

private:
    friend class GameplaySceneBuilder;

    GameplayScene(
        std::shared_ptr<const DecodedLevelGeometry> geometry,
        GameplayPalette palette,
        SceneCamera camera,
        SceneShip ship,
        SceneHud hud,
        SceneTransition transition,
        uint64_t simulation_tick)
        : geometry_(std::move(geometry)),
          palette_(std::move(palette)),
          camera_(camera),
          ship_(ship),
          hud_(hud),
          transition_(transition),
          simulation_tick_(simulation_tick) {}

    std::shared_ptr<const DecodedLevelGeometry> geometry_;
    GameplayPalette palette_{};
    SceneCamera camera_{};
    SceneShip ship_{};
    SceneHud hud_{};
    SceneTransition transition_{};
    uint64_t simulation_tick_ = 0;
};

class GameplaySceneBuilder {
public:
    GameplaySceneBuilder(
        std::shared_ptr<const DecodedLevelGeometry> geometry,
        GameplayPalette palette,
        GameplayConfig config)
        : geometry_(std::move(geometry)),
          palette_(std::move(palette)),
          config_(config) {
        if (!geometry_) {
            throw std::invalid_argument(
                "scene builder requires decoded geometry");
        }
    }

    GameplayScene build(
        const GameplayState& state,
        const GameplayPersistent& persistent,
        uint64_t simulation_tick,
        SceneTransition transition = {}) const {
        const uint32_t row =
            state.position.x >> 16;
        const uint16_t distance =
            row >= geometry_->rows()
            ? 0
            : static_cast<uint16_t>(
                  geometry_->rows() - row);
        const uint32_t speed_bits =
            static_cast<uint32_t>(state.forward_velocity);
        const uint16_t speed =
            static_cast<uint16_t>(speed_bits >> 8);
        const bool warning_resource =
            state.crash == CrashType::FuelOut ||
            state.crash == CrashType::OxygenOut;
        const bool warning_blink =
            warning_resource &&
            state.clock % kGameplayWarningBlinkPeriod >
                kGameplayWarningBlinkPeriod / 2u;

        return GameplayScene(
            geometry_,
            palette_,
            {
                state.position.x,
                state.position.y,
                state.position.z,
            },
            {
                state.position.x,
                state.position.y,
                state.position.z,
                state.forward_velocity,
                state.steering_angle,
                state.vertical_velocity,
                state.burning_time,
                state.crash,
                persistent.on_ground != 0,
            },
            {
                state.fuel,
                state.oxygen,
                speed,
                distance,
                config_.gravity,
                config_.adjust_jumps,
                state.current_jump_adjusted != 0,
                warning_blink,
            },
            transition,
            simulation_tick);
    }

private:
    std::shared_ptr<const DecodedLevelGeometry> geometry_;
    GameplayPalette palette_{};
    GameplayConfig config_{};
};

struct InterpolatedGameplayScene {
    std::shared_ptr<const DecodedLevelGeometry> geometry;
    const GameplayPalette* palette = nullptr;
    double forward_row = 0.0;
    double cross_lane = 0.0;
    double height = 0.0;
    double forward_velocity = 0.0;
    double steering_angle = 0.0;
    double vertical_velocity = 0.0;
    SceneShip discrete_ship{};
    SceneHud hud{};
    SceneTransition transition{};
    uint64_t previous_tick = 0;
    uint64_t current_tick = 0;
    double alpha = 0.0;
};

inline double scene_lerp(
    double previous, double current, double alpha) {
    return previous + (current - previous) * alpha;
}

inline InterpolatedGameplayScene interpolate_gameplay_scene(
    const GameplayScene& previous,
    const GameplayScene& current,
    double alpha) {
    if (previous.geometry().get() != current.geometry().get()) {
        throw std::invalid_argument(
            "cannot interpolate scenes from different level geometry");
    }
    if (!std::isfinite(alpha)) {
        throw std::invalid_argument(
            "scene interpolation alpha must be finite");
    }
    if (alpha < 0.0) alpha = 0.0;
    if (alpha > 1.0) alpha = 1.0;

    const SceneCamera& a = previous.camera();
    const SceneCamera& b = current.camera();
    const SceneShip& sa = previous.ship();
    const SceneShip& sb = current.ship();
    return {
        current.geometry(),
        &current.palette(),
        scene_lerp(a.row(), b.row(), alpha),
        scene_lerp(a.lane(), b.lane(), alpha),
        scene_lerp(a.height(), b.height(), alpha),
        scene_lerp(
            static_cast<double>(sa.forward_velocity),
            static_cast<double>(sb.forward_velocity),
            alpha),
        scene_lerp(
            static_cast<double>(sa.steering_angle),
            static_cast<double>(sb.steering_angle),
            alpha),
        scene_lerp(
            static_cast<double>(sa.vertical_velocity),
            static_cast<double>(sb.vertical_velocity),
            alpha),
        current.ship(),
        current.hud(),
        current.transition(),
        previous.simulation_tick(),
        current.simulation_tick(),
        alpha,
    };
}

} // namespace skyroads
