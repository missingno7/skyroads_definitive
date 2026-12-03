// Deterministic, non-interactive reference executable for the detached
// product shell.  This is intentionally a state/digest runner, not a claim of
// complete faithful or enhanced presentation.
#include "app_product.hpp"
#include "road_run.hpp"

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

class Fnv1a64 {
public:
    void u8(uint8_t value) {
        value_ ^= value;
        value_ *= UINT64_C(1099511628211);
    }

    void u16(uint16_t value) {
        u8(static_cast<uint8_t>(value));
        u8(static_cast<uint8_t>(value >> 8));
    }

    void u32(uint32_t value) {
        u16(static_cast<uint16_t>(value));
        u16(static_cast<uint16_t>(value >> 16));
    }

    void u64(uint64_t value) {
        u32(static_cast<uint32_t>(value));
        u32(static_cast<uint32_t>(value >> 32));
    }

    void text(const char* value) {
        while (*value != '\0') {
            u8(static_cast<uint8_t>(*value));
            ++value;
        }
        u8(0);
    }

    std::string hex() const {
        std::ostringstream output;
        output << std::hex << std::setfill('0')
               << std::setw(16) << value_;
        return output.str();
    }

private:
    uint64_t value_ = UINT64_C(14695981039346656037);
};

void digest_coordinates(
    Fnv1a64& digest,
    const skyroads::Coordinates& position) {
    digest.u32(position.x);
    digest.u16(position.y);
    digest.u16(position.z);
}

void digest_state(
    Fnv1a64& digest,
    const skyroads::GameplayState& state) {
    digest_coordinates(digest, state.position);
    digest.u32(static_cast<uint32_t>(state.forward_velocity));
    digest.u16(static_cast<uint16_t>(state.steering_angle));
    digest.u16(static_cast<uint16_t>(state.sink_velocity));
    digest.u16(static_cast<uint16_t>(state.vertical_velocity));
    digest.u32(
        static_cast<uint32_t>(state.jump_velocity_adjustment));
    digest.u16(state.current_jump_adjusted);
    digest.u16(state.fuel);
    digest.u16(state.oxygen);
    digest.u16(static_cast<uint16_t>(state.crash));
    digest.u16(state.crash_time);
    digest.u16(state.burning_time);
    digest.u16(
        static_cast<uint16_t>(state.vertical_acceleration));
    digest.u16(state.clock);
    digest.u16(state.sound_started_at);
}

class PatternInput final : public skyroads::AppInputAdapter {
public:
    explicit PatternInput(std::string pattern)
        : pattern_(std::move(pattern)) {
        if (pattern_ != "idle" &&
            pattern_ != "cruise" &&
            pattern_ != "slalom" &&
            pattern_ != "jump") {
            throw std::invalid_argument(
                "unknown input pattern: " + pattern_);
        }
    }

    skyroads::InputActions read_actions(
        std::uint64_t tick) override {
        skyroads::InputActions actions;
        if (pattern_ == "idle") {
            return actions;
        }
        actions.throttle = 1;
        if (pattern_ == "slalom") {
            actions.steer =
                (tick / 24u) % 2u == 0 ? int16_t{-1} : int16_t{1};
        }
        if (pattern_ == "jump") {
            actions.jump = tick % 72u == 8u;
        }
        return actions;
    }

private:
    std::string pattern_;
};

class DigestVideo final : public skyroads::AppVideoAdapter {
public:
    void begin_level(
        std::size_t playable_level,
        std::size_t archive_index,
        std::size_t world,
        const skyroads::DecodedRoadLevel& level,
        const skyroads::TrekArchive& trek,
        const skyroads::GameplayVisualAssets& visuals,
        const skyroads::IndexedFrame& bootstrap,
        const skyroads::GameplayPalette& palette) override {
        tag(1);
        digest_.u64(playable_level);
        digest_.u64(archive_index);
        digest_.u64(world);
        digest_.u64(level.rows.size());
        digest_.u16(level.config.gravity);
        digest_.u16(level.config.fuel_distance);
        digest_.u16(level.config.oxygen_time);
        digest_.u64(trek.phases().size());
        const skyroads::IndexedShipFrame first_ship =
            visuals.ship_frame(0);
        for (uint8_t pixel : first_ship.pixels) {
            digest_.u8(pixel);
        }
        for (uint8_t pixel : bootstrap) {
            digest_.u8(pixel);
        }
        for (const auto& color : palette) {
            digest_.u8(color.red);
            digest_.u8(color.green);
            digest_.u8(color.blue);
        }
    }

    void begin_game_scratch() override {
        tag(2);
    }

    void reset_dashboard(
        const skyroads::GameplayDashboardReset& reset) override {
        tag(3);
        digest_.u16(reset.speed);
        digest_.u16(reset.oxygen);
        digest_.u16(reset.fuel);
        digest_.u16(reset.distance);
        digest_.u16(reset.adjusting);
        digest_.u16(reset.warning_blink);
    }

    void reset_page() override {
        tag(4);
    }

    void restore_background(
        const skyroads::GameplayBackgroundRestore& restore) override {
        tag(5);
        digest_.u8(static_cast<uint8_t>(restore.video_mode));
        digest_.u8(static_cast<uint8_t>(restore.target));
        digest_.u16(restore.x);
        digest_.u16(restore.y);
        digest_.u16(restore.width);
        digest_.u16(restore.height);
    }

    void draw_gravity_indicator(
        const skyroads::GameplayGravityIndicator& indicator) override {
        tag(6);
        digest_.u16(indicator.x);
        digest_.u16(indicator.y);
        digest_.u16(indicator.value);
        digest_.u16(indicator.digits);
    }

    uint16_t select_jump_pose(
        int16_t vertical_velocity, uint16_t height) override {
        tag(7);
        digest_.u16(static_cast<uint16_t>(vertical_velocity));
        digest_.u16(height);
        return 1;
    }

    uint16_t select_turn_pose(
        uint16_t cross_road_coordinate) override {
        tag(8);
        digest_.u16(cross_road_coordinate);
        return 1;
    }

    void draw_opening_ship(
        const skyroads::GameplayOpeningShip& opening) override {
        tag(9);
        digest_.u16(opening.screen_x);
        digest_.u16(opening.screen_y);
        digest_.u16(opening.screen_z);
        digest_.u16(opening.sprite_index);
        digest_.u8(opening.inside_tunnel ? 1 : 0);
        digest_.u16(opening.surface_relative_height);
        digest_.u8(
            static_cast<uint8_t>(opening.video_mode));
    }

    void palette_transition(
        skyroads::GameplayPaletteTransition transition,
        uint16_t ticks) override {
        tag(10);
        digest_.u8(static_cast<uint8_t>(transition));
        digest_.u16(ticks);
    }

    void draw_gameplay_frame(
        const skyroads::GameplayState& state,
        bool sticky) override {
        tag(11);
        digest_state(digest_, state);
        digest_.u8(sticky ? 1 : 0);
        ++gameplay_frames_;
    }

    void draw_gameplay_controls(
        const skyroads::GameplayState& state) override {
        tag(12);
        digest_.u16(state.fuel);
        digest_.u16(state.oxygen);
        digest_.u32(
            static_cast<uint32_t>(state.forward_velocity));
        digest_.u16(state.clock);
    }

    void switch_pages(uint16_t visible_page) override {
        tag(13);
        digest_.u16(visible_page);
    }

    void initialize_completion_screen() override {
        tag(14);
    }

    void draw_completion_message(
        const skyroads::GameplayCompletionDisplay& display,
        const char* text) override {
        tag(15);
        digest_.u8(static_cast<uint8_t>(display.message));
        digest_.u16(display.x);
        digest_.u16(display.y);
        digest_.u16(display.color);
        digest_.text(text);
    }

    void delay_ticks(uint16_t ticks) override {
        tag(16);
        digest_.u16(ticks);
    }

    std::string digest() const {
        return digest_.hex();
    }

    std::uint64_t gameplay_frames() const {
        return gameplay_frames_;
    }

private:
    void tag(uint8_t value) {
        digest_.u8(UINT8_C(0xA5));
        digest_.u8(value);
    }

    Fnv1a64 digest_;
    std::uint64_t gameplay_frames_ = 0;
};

class DigestAudio final : public skyroads::AppAudioAdapter {
public:
    bool sound_busy(const skyroads::GameplayState& state,
                    const skyroads::GameplaySfxTape& tick) const override {
        return gate_.busy(state, tick);
    }

    void emit_sfx(
        const skyroads::GameplaySfxEmission& emission) override {
        gate_.emitted(emission.event, emission.clock);
        digest_.u8(UINT8_C(0x5A));
        digest_.u16(skyroads::sfx_selector(emission.event));
        digest_.u16(emission.clock);
        digest_coordinates(digest_, emission.position);
        digest_.u32(
            static_cast<uint32_t>(emission.forward_velocity));
        digest_.u16(emission.fuel);
        digest_.u16(emission.oxygen);
        digest_.u16(static_cast<uint16_t>(emission.crash));
        digest_.u16(emission.burning_time);
        ++events_;
    }

    std::string digest() const {
        return digest_.hex();
    }

    std::uint64_t events() const {
        return events_;
    }

private:
    Fnv1a64 digest_;
    std::uint64_t events_ = 0;
    skyroads::GameplaySoundGate gate_;  // the Sound Blaster the headless run assumes
};

std::uint64_t parse_unsigned(
    const std::string& text,
    const char* option) {
    std::size_t consumed = 0;
    unsigned long long value = 0;
    try {
        value = std::stoull(text, &consumed, 10);
    } catch (const std::exception&) {
        throw std::invalid_argument(
            std::string(option) +
            " requires an unsigned decimal integer");
    }
    if (consumed != text.size()) {
        throw std::invalid_argument(
            std::string(option) +
            " requires an unsigned decimal integer");
    }
    return static_cast<std::uint64_t>(value);
}

const char* exit_name(
    skyroads::GameplaySessionExit exit) {
    switch (exit) {
    case skyroads::GameplaySessionExit::Aborted:
        return "budget";
    case skyroads::GameplaySessionExit::TerminalCrash:
        return "crash";
    case skyroads::GameplaySessionExit::RoadCompleted:
        return "complete";
    }
    return "unknown";
}

void print_usage(const char* program) {
    std::cout
        << "usage: " << program
        << " --assets <directory> [--level 1..30]"
           " [--ticks N] [--pattern idle|cruise|slalom|jump]"
           " [--adjust-jumps]\n"
        << "Runs the detached deterministic gameplay/product shell.\n"
        << "This headless reference emits state and adapter digests;"
           " it does not display pixels or play audio.\n";
}

} // namespace

int main(int argc, char** argv) {
    try {
        std::filesystem::path assets;
        std::size_t level = 1;
        std::uint64_t ticks = 180;
        std::string pattern = "cruise";
        bool adjust_jumps = false;

        for (int index = 1; index < argc; ++index) {
            const std::string option = argv[index];
            if (option == "--help" || option == "-h") {
                print_usage(argv[0]);
                return 0;
            }
            if (option == "--adjust-jumps") {
                adjust_jumps = true;
                continue;
            }
            if (option == "--assets" ||
                option == "--level" ||
                option == "--ticks" ||
                option == "--pattern") {
                if (index + 1 >= argc) {
                    throw std::invalid_argument(
                        option + " requires a value");
                }
                const std::string value = argv[++index];
                if (option == "--assets") {
                    assets = value;
                } else if (option == "--level") {
                    const std::uint64_t parsed =
                        parse_unsigned(value, "--level");
                    if (parsed < 1 ||
                        parsed > skyroads::kPlayableLevelCount) {
                        throw std::out_of_range(
                            "--level must be between 1 and 30");
                    }
                    level = static_cast<std::size_t>(parsed);
                } else if (option == "--ticks") {
                    ticks = parse_unsigned(value, "--ticks");
                } else {
                    pattern = value;
                }
                continue;
            }
            throw std::invalid_argument(
                "unknown option: " + option);
        }

        if (assets.empty()) {
            throw std::invalid_argument(
                "--assets is required");
        }

        PatternInput input(pattern);
        DigestVideo video;
        DigestAudio audio;
        const skyroads::ProductResources resources =
            skyroads::ProductResources::load(*skyroads::open_directory_provider(assets));

        skyroads::ProductRunRequest request;
        request.playable_level = level - 1u;
        request.maximum_displayed_frames = ticks;
        request.adjust_jumps = adjust_jumps;
        // The shipping road loop: ProductRoadDriver over the native RoadRun.
        skyroads::ProductRoadDriver driver(resources, request, input, video, audio);
        driver.open();
        for (;;) {
            const std::uint64_t shown = driver.run().displayed_frames();
            if (!driver.frame(shown >= ticks || input.escape_requested(shown))) break;
        }
        driver.close();
        const skyroads::ProductRunResult result = driver.result();

        if (video.gameplay_frames() !=
                result.displayed_frames ||
            audio.events() != result.emitted_sfx) {
            throw std::logic_error(
                "adapter accounting differs from product accounting");
        }

        const skyroads::GameplayState& state =
            result.game.session.gameplay;
        Fnv1a64 state_digest;
        digest_state(state_digest, state);
        const skyroads::GameplayPersistent& persistent =
            result.game.session.persistent;
        state_digest.u16(persistent.jump_adjusted);
        state_digest.u16(persistent.jumping);
        state_digest.u16(persistent.jump_start_height);
        state_digest.u16(persistent.on_ground);
        state_digest.u16(persistent.slippery);
        state_digest.u16(persistent.sticky);
        state_digest.u16(persistent.sink_distance);
        state_digest.u16(persistent.previous_target_height);

        std::cout
            << "SKYROADS_HEADLESS_V1"
            << " level=" << level
            << " archive=" << result.archive_index
            << " world=" << result.world
            << " frames=" << result.displayed_frames
            << " ticks=" << result.simulation_ticks
            << " exit=" << exit_name(result.game.result.exit)
            << " crash="
            << static_cast<uint16_t>(result.game.result.crash)
            << " x=" << state.position.x
            << " y=" << state.position.y
            << " z=" << state.position.z
            << " fuel=" << state.fuel
            << " oxygen=" << state.oxygen
            << " sfx=" << result.emitted_sfx
            << " state_digest=" << state_digest.hex()
            << " video_digest=" << video.digest()
            << " audio_digest=" << audio.digest()
            << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr
            << "skyroads-product-headless: "
            << error.what() << '\n';
        return 1;
    }
}
