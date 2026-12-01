// SkyRoads Definitive gameplay verification harness (skyroads-verify).
//
// Two independent drivers execute the same road with the same inputs:
//
//  * ProductDriver calls the real skyroads::run_product_level (the shipping
//    ProductHost in app_product.cpp).  Adapters observe every displayed frame
//    and every control read, but a frame that runs two ticks (forged30) hides
//    the intermediate state from them.
//  * TraceDriver runs the same pure game()/game_body templates with a
//    TraceHost that mirrors ProductHost and additionally observes the
//    session after every physics tick and at every control read.  This is
//    what produces the per-tick hash trace.
//
// A cross-check requires both drivers to agree on every displayed frame's
// state hash, every control read, the final session and all accounting, so
// a change to ProductHost that the trace mirror does not reproduce is
// detected instead of silently diverging.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "app_product.hpp"
#include "asset_provider.hpp"
#include "demo_controller.hpp"
#include "faithful_frame.hpp"
#include "gameplay_scene.hpp"
#include "product_flow.hpp"
#include "product_presentation.hpp"
#include "product_scene_mesh.hpp"
#include "state_hash.hpp"

namespace skyroads::verify {

// ------------------------------------------------------------- inputs

// Input bitmask used by scripts and traces (our format, not DEMO.REC's).
inline constexpr uint8_t kInUp = 0x01;     // throttle +1
inline constexpr uint8_t kInDown = 0x02;   // throttle -1
inline constexpr uint8_t kInLeft = 0x04;   // steer -1
inline constexpr uint8_t kInRight = 0x08;  // steer +1
inline constexpr uint8_t kInJump = 0x10;
inline constexpr uint8_t kInMask = 0x1F;

inline InputActions actions_from_mask(uint8_t mask) {
    InputActions a;
    a.throttle = static_cast<int16_t>(
        ((mask & kInUp) ? 1 : 0) - ((mask & kInDown) ? 1 : 0));
    a.steer = static_cast<int16_t>(
        ((mask & kInRight) ? 1 : 0) - ((mask & kInLeft) ? 1 : 0));
    a.jump = (mask & kInJump) != 0;
    return a;
}

inline uint8_t mask_from_actions(const InputActions& a) {
    uint8_t m = 0;
    if (a.throttle > 0) m |= kInUp;
    if (a.throttle < 0) m |= kInDown;
    if (a.steer < 0) m |= kInLeft;
    if (a.steer > 0) m |= kInRight;
    if (a.jump) m |= kInJump;
    return m;
}

inline std::string mask_text(uint8_t mask) {
    if (mask == 0) return "-";
    std::string s;
    if (mask & kInUp) s += 'U';
    if (mask & kInDown) s += 'D';
    if (mask & kInLeft) s += 'L';
    if (mask & kInRight) s += 'R';
    if (mask & kInJump) s += 'J';
    return s;
}

inline uint8_t parse_mask(const std::string& token) {
    if (token == "-" || token == "0") return 0;
    if (token.size() > 2 && token[0] == '0' &&
        (token[1] == 'x' || token[1] == 'X')) {
        const unsigned long v = std::stoul(token.substr(2), nullptr, 16);
        if (v > kInMask) throw std::invalid_argument("mask out of range: " + token);
        return static_cast<uint8_t>(v);
    }
    uint8_t m = 0;
    for (char c : token) {
        switch (c) {
        case 'U': case 'u': m |= kInUp; break;
        case 'D': case 'd': m |= kInDown; break;
        case 'L': case 'l': m |= kInLeft; break;
        case 'R': case 'r': m |= kInRight; break;
        case 'J': case 'j': m |= kInJump; break;
        default:
            throw std::invalid_argument("bad input token: " + token);
        }
    }
    return m;
}

enum class ScriptUnit : uint8_t {
    // Entry i is used by the i-th control read (one per displayed frame
    // for keyboard; the original game.c sampling point).
    Frame,
    // Entry i is used by the control read that precedes physics tick i
    // (ticks completed so far).  Cadence-independent semantics.
    Tick,
};

// SKYROADS_INPUT_V1 text format (docs/accuracy/README.md):
//   # comment
//   SKYROADS_INPUT_V1
//   unit frame|tick
//   <count> <mask>        mask = '-', letters UDLRJ, or 0xNN
// Indices past the end read as no input.
class InputScript {
public:
    ScriptUnit unit = ScriptUnit::Frame;
    std::string name;
    std::vector<uint8_t> masks;

    uint8_t at(uint64_t index) const {
        return index < masks.size() ? masks[static_cast<std::size_t>(index)] : 0;
    }

    static InputScript parse(const std::string& text, std::string name) {
        InputScript s;
        s.name = std::move(name);
        std::istringstream in(text);
        std::string line;
        bool header = false;
        std::size_t line_no = 0;
        while (std::getline(in, line)) {
            ++line_no;
            const auto hash = line.find('#');
            if (hash != std::string::npos) line.erase(hash);
            std::istringstream words(line);
            std::string a, b, extra;
            if (!(words >> a)) continue;
            if (!header) {
                if (a != "SKYROADS_INPUT_V1")
                    throw std::invalid_argument("input script lacks SKYROADS_INPUT_V1 header");
                header = true;
                continue;
            }
            words >> b;
            if (words >> extra)
                throw std::invalid_argument("input script line " + std::to_string(line_no) + " has extra tokens");
            if (a == "unit") {
                if (b == "frame") s.unit = ScriptUnit::Frame;
                else if (b == "tick") s.unit = ScriptUnit::Tick;
                else throw std::invalid_argument("unknown unit: " + b);
                continue;
            }
            if (b.empty())
                throw std::invalid_argument("input script line " + std::to_string(line_no) + " needs <count> <mask>");
            const unsigned long count = std::stoul(a);
            if (count > 10000000ul) throw std::invalid_argument("input count too large");
            s.masks.insert(s.masks.end(), count, parse_mask(b));
        }
        if (!header) throw std::invalid_argument("empty input script");
        return s;
    }

    static InputScript load(const std::filesystem::path& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) throw std::runtime_error("cannot read input script: " + path.string());
        std::ostringstream text;
        text << f.rdbuf();
        return parse(text.str(), path.filename().string());
    }

    std::string serialize() const {
        std::ostringstream out;
        out << "SKYROADS_INPUT_V1\n# " << name << "\nunit "
            << (unit == ScriptUnit::Frame ? "frame" : "tick") << '\n';
        std::size_t i = 0;
        while (i < masks.size()) {
            std::size_t j = i;
            while (j < masks.size() && masks[j] == masks[i]) ++j;
            out << (j - i) << ' ' << mask_text(masks[i]) << '\n';
            i = j;
        }
        return out.str();
    }

    uint64_t digest() const {
        StateHasher h;
        h.u8(static_cast<uint8_t>(unit));
        for (uint8_t m : masks) h.u8(m);
        h.u64(masks.size());
        return h.value();
    }

    // The patterns of app_headless.cpp (indexed by control-read ordinal).
    static InputScript pattern(const std::string& kind, std::size_t length) {
        InputScript s;
        s.name = kind;
        s.unit = ScriptUnit::Frame;
        s.masks.resize(length, 0);
        for (std::size_t i = 0; i < length; ++i) {
            uint8_t m = kInUp;
            if (kind == "idle") m = 0;
            else if (kind == "cruise") {}
            else if (kind == "slalom") m |= ((i / 24u) % 2u == 0) ? kInLeft : kInRight;
            else if (kind == "jump") { if (i % 72u == 8u) m |= kInJump; }
            else throw std::invalid_argument("unknown pattern: " + kind);
            s.masks[i] = m;
        }
        return s;
    }

    // Seeded random run-length input for fuzzing (tick-indexed so the same
    // script means the same thing under every cadence).
    static InputScript random(uint64_t seed, std::size_t length) {
        InputScript s;
        s.name = "random-" + std::to_string(seed);
        s.unit = ScriptUnit::Tick;
        uint64_t state = seed * UINT64_C(0x9E3779B97F4A7C15) + 0x5EED;
        auto next = [&]() {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            return state;
        };
        while (s.masks.size() < length) {
            const std::size_t run = 1 + next() % 40;
            const uint64_t r = next();
            uint8_t m = 0;
            const unsigned t = r % 10;  // throttle: mostly up
            if (t < 7) m |= kInUp; else if (t == 7) m |= kInDown;
            const unsigned st = (r >> 8) % 6;  // steer
            if (st == 0) m |= kInLeft; else if (st == 1) m |= kInRight;
            else if (st == 2) m |= kInLeft | kInRight;
            if ((r >> 16) % 9 == 0) m |= kInJump;
            if ((r >> 24) % 23 == 0) m |= kInUp | kInDown;  // both keys
            s.masks.insert(s.masks.end(), std::min(run, length - s.masks.size()), m);
        }
        return s;
    }
};

// ------------------------------------------------------------- results

struct ReadEvent {
    uint64_t ordinal = 0;
    uint64_t ticks_done = 0;
    uint64_t frame = 0;
    uint8_t mask = 0;
    uint64_t hash = 0;  // authoritative hash at the read
};

struct TickEvent {
    uint64_t tick = 0;
    uint64_t frame = 0;
    uint8_t mask = 0;
    bool road_end = false;
    uint64_t hash = 0;  // authoritative hash after the tick
    GameplayState state{};
    uint16_t on_ground = 0;
};

struct RunSummary {
    std::string exit;
    uint16_t crash = 0;
    uint64_t frames = 0;
    uint64_t reads = 0;
    uint64_t ticks = 0;
    uint64_t sfx = 0;
    uint64_t final_session_hash = 0;
    uint64_t frame_digest = 0;  // over displayed-frame GameplayState hashes
    uint64_t read_digest = 0;   // over control-read masks
    uint64_t trace_digest = 0;  // over every tick/read event (TraceDriver)
    uint64_t video_digest = 0;  // adapter-call digest (DigestVideo only)
    uint64_t sfx_digest = 0;
    uint64_t pixel_digest = 0;  // faithful adapter only
    uint64_t scene_digest = 0;  // scene adapter only
    std::vector<uint64_t> frame_hashes;
    std::vector<uint8_t> read_masks;
    std::vector<ReadEvent> read_events;
    std::vector<TickEvent> tick_events;
    std::vector<std::string> invariant_failures;
};

inline const char* exit_name(GameplaySessionExit exit) {
    switch (exit) {
    case GameplaySessionExit::Aborted: return "budget";
    case GameplaySessionExit::TerminalCrash: return "crash";
    case GameplaySessionExit::RoadCompleted: return "complete";
    }
    return "unknown";
}

// ------------------------------------------------------------- video adapters

// Shared bookkeeping wrapper: every driver runs its presentation adapter
// through this tap, which records displayed-frame hashes and publishes the
// last displayed state (the SDL shell's GameplayBridgeState equivalent).
class VideoTap final : public AppVideoAdapter {
public:
    explicit VideoTap(AppVideoAdapter& inner) : inner_(inner) {}

    std::vector<uint64_t> frame_hashes;
    GameplayState last_displayed{};
    bool has_displayed = false;
    int timer_phase = 0;
    uint32_t initial_intervals = 1;

    int gameplay_timer_count_phase() const override { return timer_phase; }
    uint32_t initial_gameplay_timer_intervals() const override { return initial_intervals; }

    void begin_level(std::size_t a, std::size_t b, std::size_t c,
                     const DecodedRoadLevel& level, const TrekArchive& trek,
                     const GameplayVisualAssets& visuals, const IndexedFrame& bootstrap,
                     const GameplayPalette& palette) override {
        inner_.begin_level(a, b, c, level, trek, visuals, bootstrap, palette);
    }
    void begin_game_scratch() override { inner_.begin_game_scratch(); }
    void reset_dashboard(const GameplayDashboardReset& r) override { inner_.reset_dashboard(r); }
    void reset_page() override { inner_.reset_page(); }
    void restore_background(const GameplayBackgroundRestore& r) override { inner_.restore_background(r); }
    void draw_gravity_indicator(const GameplayGravityIndicator& i) override { inner_.draw_gravity_indicator(i); }
    uint16_t select_jump_pose(int16_t v, uint16_t h) override { return inner_.select_jump_pose(v, h); }
    uint16_t select_turn_pose(uint16_t c) override { return inner_.select_turn_pose(c); }
    void draw_opening_ship(const GameplayOpeningShip& o) override { inner_.draw_opening_ship(o); }
    void palette_transition(GameplayPaletteTransition t, uint16_t ticks) override { inner_.palette_transition(t, ticks); }
    void draw_gameplay_frame(const GameplayState& state, bool sticky) override {
        frame_hashes.push_back(gameplay_state_hash(state));
        last_displayed = state;
        has_displayed = true;
        inner_.draw_gameplay_frame(state, sticky);
    }
    void draw_gameplay_controls(const GameplayState& state) override { inner_.draw_gameplay_controls(state); }
    void begin_road_end() override { inner_.begin_road_end(); }
    uint16_t road_end_clock_advance(uint16_t current) const override { return inner_.road_end_clock_advance(current); }
    void switch_pages(uint16_t page) override { inner_.switch_pages(page); }
    void initialize_completion_screen() override { inner_.initialize_completion_screen(); }
    void draw_completion_message(const GameplayCompletionDisplay& d, const char* t) override { inner_.draw_completion_message(d, t); }
    void delay_ticks(uint16_t ticks) override { inner_.delay_ticks(ticks); }

private:
    AppVideoAdapter& inner_;
};

// Does nothing at all; poses are constant.
class NullVideo final : public AppVideoAdapter {
public:
    void begin_level(std::size_t, std::size_t, std::size_t, const DecodedRoadLevel&,
                     const TrekArchive&, const GameplayVisualAssets&, const IndexedFrame&,
                     const GameplayPalette&) override {}
    void begin_game_scratch() override {}
    void reset_dashboard(const GameplayDashboardReset&) override {}
    void reset_page() override {}
    void restore_background(const GameplayBackgroundRestore&) override {}
    void draw_gravity_indicator(const GameplayGravityIndicator&) override {}
    uint16_t select_jump_pose(int16_t, uint16_t) override { return 0; }
    uint16_t select_turn_pose(uint16_t) override { return 0; }
    void draw_opening_ship(const GameplayOpeningShip&) override {}
    void palette_transition(GameplayPaletteTransition, uint16_t) override {}
    void draw_gameplay_frame(const GameplayState&, bool) override {}
    void draw_gameplay_controls(const GameplayState&) override {}
    void switch_pages(uint16_t) override {}
    void initialize_completion_screen() override {}
    void draw_completion_message(const GameplayCompletionDisplay&, const char*) override {}
    void delay_ticks(uint16_t) override {}
};

// Digests the complete adapter call stream (as app_headless.cpp does).
class DigestVideo final : public AppVideoAdapter {
public:
    uint64_t digest() const { return h_.value(); }

    void begin_level(std::size_t playable, std::size_t archive, std::size_t world,
                     const DecodedRoadLevel& level, const TrekArchive& trek,
                     const GameplayVisualAssets&, const IndexedFrame& bootstrap,
                     const GameplayPalette& palette) override {
        tag(1);
        h_.u64(playable); h_.u64(archive); h_.u64(world);
        h_.u64(level.rows.size());
        hash_into(h_, product_gameplay_config(level, true));
        h_.u64(trek.phases().size());
        for (uint8_t p : bootstrap) h_.u8(p);
        for (const auto& c : palette) { h_.u8(c.red); h_.u8(c.green); h_.u8(c.blue); }
    }
    void begin_game_scratch() override { tag(2); }
    void reset_dashboard(const GameplayDashboardReset& r) override {
        tag(3); h_.u16(r.speed); h_.u16(r.oxygen); h_.u16(r.fuel);
        h_.u16(r.distance); h_.u16(r.adjusting); h_.u16(r.warning_blink);
    }
    void reset_page() override { tag(4); }
    void restore_background(const GameplayBackgroundRestore& r) override {
        tag(5); h_.u8(static_cast<uint8_t>(r.video_mode)); h_.u8(static_cast<uint8_t>(r.target));
        h_.u16(r.x); h_.u16(r.y); h_.u16(r.width); h_.u16(r.height);
    }
    void draw_gravity_indicator(const GameplayGravityIndicator& i) override {
        tag(6); h_.u16(i.x); h_.u16(i.y); h_.u16(i.value); h_.u16(i.digits);
    }
    uint16_t select_jump_pose(int16_t v, uint16_t height) override {
        tag(7); h_.s16(v); h_.u16(height); return 1;
    }
    uint16_t select_turn_pose(uint16_t c) override { tag(8); h_.u16(c); return 1; }
    void draw_opening_ship(const GameplayOpeningShip& o) override {
        tag(9); h_.u16(o.screen_x); h_.u16(o.screen_y); h_.u16(o.screen_z);
        h_.u16(o.sprite_index); h_.u8(o.inside_tunnel ? 1 : 0);
    }
    void palette_transition(GameplayPaletteTransition t, uint16_t ticks) override {
        tag(10); h_.u8(static_cast<uint8_t>(t)); h_.u16(ticks);
    }
    void draw_gameplay_frame(const GameplayState& s, bool sticky) override {
        tag(11); hash_into(h_, s); h_.u8(sticky ? 1 : 0);
    }
    void draw_gameplay_controls(const GameplayState& s) override {
        tag(12); h_.u16(s.fuel); h_.u16(s.oxygen); h_.s32(s.forward_velocity); h_.u16(s.clock);
    }
    void begin_road_end() override { tag(17); }
    void switch_pages(uint16_t page) override { tag(13); h_.u16(page); }
    void initialize_completion_screen() override { tag(14); }
    void draw_completion_message(const GameplayCompletionDisplay& d, const char* text) override {
        tag(15); h_.u8(static_cast<uint8_t>(d.message)); h_.u16(d.x); h_.u16(d.y);
        for (const char* p = text; *p; ++p) h_.u8(static_cast<uint8_t>(*p));
    }
    void delay_ticks(uint16_t ticks) override { tag(16); h_.u16(ticks); }

private:
    void tag(uint8_t t) { h_.tag(t); }
    StateHasher h_;
};

inline std::vector<uint8_t> serialize_road_bytes(const DecodedRoadLevel& level) {
    std::vector<uint8_t> bytes;
    bytes.reserve(level.rows.size() * kRoadLanes * 2u);
    for (const RoadRow& row : level.rows)
        for (uint16_t word : row) {
            bytes.push_back(static_cast<uint8_t>(word));
            bytes.push_back(static_cast<uint8_t>(word >> 8));
        }
    return bytes;
}

// The faithful indexed presentation path of the SDL shell
// (SdlGameplayVideo::render_state, app_sdl.cpp): pose selection, tunnel and
// shadow queries, the stateful copydif presenter and the full dashboard.
// Every frame is rendered and digested.
class FaithfulVideo final : public AppVideoAdapter {
public:
    uint64_t digest() const { return h_.value(); }
    uint64_t frames() const { return frames_; }

    void begin_level(std::size_t, std::size_t, std::size_t world,
                     const DecodedRoadLevel& level, const TrekArchive& trek,
                     const GameplayVisualAssets& visuals, const IndexedFrame&,
                     const GameplayPalette&) override {
        level_ = &level;
        trek_ = &trek;
        visuals_ = &visuals;
        world_ = world;
        road_bytes_ = serialize_road_bytes(level);
        presentation_ = {};
    }
    void begin_game_scratch() override {}
    void reset_dashboard(const GameplayDashboardReset&) override {}
    void reset_page() override {}
    void restore_background(const GameplayBackgroundRestore&) override {}
    void draw_gravity_indicator(const GameplayGravityIndicator&) override {}
    uint16_t select_jump_pose(int16_t v, uint16_t height) override { return jump_pose(v, height); }
    uint16_t select_turn_pose(uint16_t c) override { return turn_pose(c); }
    void draw_opening_ship(const GameplayOpeningShip&) override {}
    void palette_transition(GameplayPaletteTransition, uint16_t) override {}
    void draw_gameplay_frame(const GameplayState& state, bool sticky) override {
        const bool inside = inside_tunnel(state);
        uint16_t screen_height = static_cast<uint16_t>(
            static_cast<uint16_t>(state.position.z - (sticky ? 128u : 0u)) / 128u);
        const std::size_t car = ship_frame(state, inside, screen_height);
        constexpr std::array<int, 7> hotspots{{-1, -1, -1, 0, 1, 2, 4}};
        const int screen_x = static_cast<int>(state.position.y / 128u) +
                             hotspots[turn_pose(state.position.y)];
        const uint16_t left = static_cast<uint16_t>(state.position.y - 7u * 128u);
        const uint16_t right = static_cast<uint16_t>(state.position.y + 7u * 128u);
        const uint16_t surface = std::max(surface_height(state, left, inside),
                                          surface_height(state, right, inside));
        const uint16_t shadow = state.burning_time != 0
            ? UINT16_C(0x7FFF)
            : static_cast<uint16_t>(static_cast<uint16_t>(state.position.z - surface) / 128u);
        FaithfulFrameInput input;
        input.world = world_;
        input.road_palette = level_->palette;
        input.screen_x = static_cast<uint16_t>(std::clamp(screen_x, 0, 65535));
        input.road_phase = static_cast<uint16_t>(state.position.x / UINT32_C(0x2000));
        input.screen_z = screen_height;
        input.shadow_height = shadow;
        input.road = {road_bytes_.data(), road_bytes_.size(), 0};
        input.ship_frame = car;
        input.hud.forward_velocity = state.forward_velocity;
        input.hud.jump_velocity_adjustment = state.jump_velocity_adjustment;
        input.hud.oxygen = state.oxygen;
        input.hud.fuel = state.fuel;
        input.hud.track_position = state.position.x;
        input.hud.road_length = static_cast<uint16_t>(level_->rows.size());
        input.hud.gravity = level_->config.gravity;
        input.hud.current_jump_adjusted = state.current_jump_adjusted;
        input.hud.crash = state.crash;
        input.hud.clock = state.clock;
        const FaithfulFrameResult result =
            render_faithful_frame_presented(*trek_, *visuals_, input, presentation_);
        commit_faithful_presented_frame(presentation_, result.pixels);
        h_.tag(0x20);
        for (uint8_t p : result.pixels) h_.u8(p);
        for (const auto& c : result.palette) { h_.u8(c.red); h_.u8(c.green); h_.u8(c.blue); }
        ++frames_;
    }
    void draw_gameplay_controls(const GameplayState&) override {}
    void switch_pages(uint16_t) override {}
    void initialize_completion_screen() override {}
    void draw_completion_message(const GameplayCompletionDisplay&, const char*) override {}
    void delay_ticks(uint16_t) override {}

private:
    static uint16_t jump_pose(int16_t vertical_velocity, uint16_t height) {
        constexpr int16_t threshold = 355;
        if (vertical_velocity <= -threshold || height < kGameplayGround) return 2;
        if (vertical_velocity >= threshold) return 1;
        return 0;
    }
    static uint16_t turn_pose(uint16_t cross) {
        const int raw = (static_cast<int>(cross / 128u) - 95) / 46;
        return static_cast<uint16_t>(std::clamp(raw, 0, 6));
    }
    bool inside_tunnel(const GameplayState& state) const {
        const CarInsideTunnelInput in{
            static_cast<uint16_t>(state.position.x),
            static_cast<uint16_t>(state.position.x >> 16),
            state.position.y, state.position.z};
        return car_inside_tunnel(
            in,
            [&](const RoadCellResult& cell) { return product_road_word(*level_, cell); },
            [](uint16_t segment) {
                return CarInsideTunnelClipBounds{kTargetTunnelProfile.minimum(segment),
                                                 kTargetTunnelProfile.maximum(segment)};
            }).inside_tunnel;
    }
    uint16_t surface_height(const GameplayState& state, uint16_t cross, bool inside) const {
        const RoadCellResult cell = road_cell_offset(
            static_cast<uint16_t>(state.position.x),
            static_cast<uint16_t>(state.position.x >> 16), cross);
        const uint16_t word = product_road_word(*level_, cell);
        const uint16_t kind = static_cast<uint16_t>((word >> 8) & 0x0Fu);
        if (kind != 0 && !inside) {
            if (kind == 1) return 0;
            return kind >= 4 ? kGameplayDoubleRoof : kGameplayRoof;
        }
        return (word & 0x000Fu) != 0 ? kGameplayGround : 0;
    }
    std::size_t ship_frame(const GameplayState& state, bool inside, uint16_t& screen_height) const {
        if (state.burning_time != 0) {
            const uint16_t explosion = static_cast<uint16_t>(state.burning_time / 3u);
            if (explosion >= 14) { screen_height = 0; return 0; }
            return explosion;
        }
        constexpr std::array<uint16_t, 4> animation{{0, 1, 2, 1}};
        const uint16_t turn = turn_pose(state.position.y);
        const uint16_t jump = inside ? 0 : jump_pose(state.vertical_velocity, state.position.z);
        const uint16_t phase = state.crash == CrashType::FuelOut
            ? 0 : animation[(state.clock / 2u) % animation.size()];
        return static_cast<std::size_t>(14u + 3u * (turn * 3u + jump) + phase);
    }

    const DecodedRoadLevel* level_ = nullptr;
    const TrekArchive* trek_ = nullptr;
    const GameplayVisualAssets* visuals_ = nullptr;
    std::size_t world_ = 0;
    std::vector<uint8_t> road_bytes_;
    FaithfulVgaPresentationState presentation_{};
    StateHasher h_;
    uint64_t frames_ = 0;
};

struct ScenePresentationSettings {
    bool interpolation = true;  // several presents per frame at alpha < 1
    bool widescreen = false;
    int width = 1920;
    int height = 1080;
};

// Enhanced-renderer CPU side: level geometry + whole-level mesh (cached per
// road), a GameplayScene per displayed frame exactly as the SDL shell builds
// it, and the presentation packets that would be uploaded to GL.
class SceneVideo final : public AppVideoAdapter {
public:
    explicit SceneVideo(ScenePresentationSettings settings) : settings_(settings) {}
    uint64_t digest() const { return h_.value(); }

    void begin_level(std::size_t playable, std::size_t archive, std::size_t,
                     const DecodedRoadLevel& level, const TrekArchive&,
                     const GameplayVisualAssets&, const IndexedFrame&,
                     const GameplayPalette& palette) override {
        const auto key = std::make_pair(archive, level.rows.size());
        auto found = cache_.find(key);
        if (found == cache_.end()) {
            Entry e;
            e.geometry = DecodedLevelGeometry::decode(level, playable);
            e.mesh = build_product_scene_mesh(e.geometry);
            found = cache_.emplace(key, std::move(e)).first;
        }
        entry_ = &found->second;
        builder_ = std::make_unique<GameplaySceneBuilder>(
            entry_->geometry, palette, product_gameplay_config(level, true));
        previous_.reset();
        current_.reset();
        tick_ = 0;
        page_ = 0;
        h_.tag(0x30);
        h_.u64(entry_->mesh->identity());
        h_.u64(entry_->mesh->vertices().size());
    }
    void begin_game_scratch() override {}
    void reset_dashboard(const GameplayDashboardReset&) override {}
    void reset_page() override {}
    void restore_background(const GameplayBackgroundRestore&) override {}
    void draw_gravity_indicator(const GameplayGravityIndicator&) override {}
    uint16_t select_jump_pose(int16_t, uint16_t) override { return 2; }
    uint16_t select_turn_pose(uint16_t) override { return 6; }
    void draw_opening_ship(const GameplayOpeningShip&) override {}
    void palette_transition(GameplayPaletteTransition, uint16_t) override {}
    void draw_gameplay_frame(const GameplayState& state, bool sticky) override {
        GameplayPersistent p{};
        p.on_ground = state.position.z <= kGameplayGround ? 1u : 0u;
        p.sticky = sticky ? 1u : 0u;
        SceneTransition transition;
        transition.visible_page = page_;
        GameplayScene next = builder_->build(state, p, tick_++, transition);
        previous_ = current_ ? *current_ : next;
        current_ = next;
    }
    void draw_gameplay_controls(const GameplayState&) override {
        // The SDL shell presents inside the frame wait; mirror that here.
        if (!current_ || !previous_) return;
        ProductViewportRequest request;
        request.drawable_width = settings_.width;
        request.drawable_height = settings_.height;
        request.mode = ProductPresentationMode::EnhancedGeometry;
        request.widescreen = settings_.widescreen;
        const int presents = settings_.interpolation ? 4 : 1;
        for (int i = 1; i <= presents; ++i) {
            const double alpha = static_cast<double>(i) / presents;
            const ProductPresentationPacket packet = make_product_presentation_packet(
                entry_->mesh, *previous_, *current_, alpha, request);
            const InterpolatedGameplayScene lerp =
                interpolate_gameplay_scene(*previous_, *current_, alpha);
            mix(packet.sample.forward_row);
            mix(packet.sample.cross_lane);
            mix(packet.sample.height);
            mix(lerp.vertical_velocity);
            h_.u32(static_cast<uint32_t>(packet.viewport.content.width));
            h_.u16(packet.sample.hud.fuel);
            h_.u16(packet.sample.hud.oxygen);
        }
    }
    void switch_pages(uint16_t page) override { page_ = page; }
    void initialize_completion_screen() override {}
    void draw_completion_message(const GameplayCompletionDisplay&, const char*) override {}
    void delay_ticks(uint16_t) override {}

private:
    void mix(double value) {
        uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof bits);
        h_.u64(bits);
    }
    struct Entry {
        std::shared_ptr<const DecodedLevelGeometry> geometry;
        std::shared_ptr<const ProductSceneMesh> mesh;
    };
    ScenePresentationSettings settings_;
    std::map<std::pair<std::size_t, std::size_t>, Entry> cache_;
    Entry* entry_ = nullptr;
    std::unique_ptr<GameplaySceneBuilder> builder_;
    std::optional<GameplayScene> previous_;
    std::optional<GameplayScene> current_;
    uint64_t tick_ = 0;
    uint16_t page_ = 0;
    StateHasher h_;
};

// ------------------------------------------------------------- audio

class TraceAudio final : public AppAudioAdapter {
public:
    uint64_t digest() const { return h_.value(); }
    uint64_t events = 0;
    uint64_t advanced = 0;       // total logical ticks scheduled
    uint64_t last_advance = 0;   // ticks scheduled by the latest call

    bool sound_busy(const GameplayState& state) const override {
        return gameplay_detail::timer_sound_playing(state);
    }
    void emit_sfx(const GameplaySfxEmission& e) override {
        h_.tag(0x40);
        h_.u16(sfx_selector(e.event));
        h_.u16(e.clock);
        h_.u32(e.position.x); h_.u16(e.position.y); h_.u16(e.position.z);
        h_.s32(e.forward_velocity);
        h_.u16(e.fuel); h_.u16(e.oxygen);
        h_.u16(static_cast<uint16_t>(e.crash));
        h_.u16(e.burning_time);
        ++events;
    }
    void advance_by(uint32_t ticks) override {
        advanced += ticks;
        last_advance = ticks;
    }

private:
    StateHasher h_;
};

// ------------------------------------------------------------- run config

enum class DemoIndexing : uint8_t {
    // DemoController::sample(current session x) at each per-tick read: the
    // game.c behaviour (demo_controls[x/(65536/40)] inside the tick loop).
    Live,
    // The SDL shell's behaviour: x of the last *displayed* frame
    // (GameplayBridgeState filled by the video adapter).
    DisplayBridge,
};

enum class VideoKind : uint8_t { Null, Digest, Faithful, Scene, SceneWide, SceneNoInterp, All };

inline const char* video_kind_name(VideoKind k) {
    switch (k) {
    case VideoKind::Null: return "null";
    case VideoKind::Digest: return "digest";
    case VideoKind::Faithful: return "faithful";
    case VideoKind::Scene: return "scene";
    case VideoKind::SceneWide: return "scene-wide";
    case VideoKind::SceneNoInterp: return "scene-nointerp";
    case VideoKind::All: return "all";
    }
    return "?";
}

inline VideoKind parse_video_kind(const std::string& s) {
    for (VideoKind k : {VideoKind::Null, VideoKind::Digest, VideoKind::Faithful, VideoKind::Scene,
                        VideoKind::SceneWide, VideoKind::SceneNoInterp, VideoKind::All})
        if (s == video_kind_name(k)) return k;
    throw std::invalid_argument("unknown video adapter: " + s);
}

inline ProductFrameCadence parse_cadence(const std::string& s) {
    if (s == "original36") return ProductFrameCadence::Original36;
    if (s == "forged30") return ProductFrameCadence::Forged30;
    throw std::invalid_argument("unknown cadence: " + s);
}

struct RunConfig {
    bool attract = false;
    std::size_t playable_level = 0;
    ProductFrameCadence cadence = ProductFrameCadence::Original36;
    bool adjust_jumps = true;  // sky2.c enables it globally
    uint64_t max_frames = 900;
    bool demo = false;  // GameplayControlDevice::Demo with DEMO.REC
    DemoIndexing demo_indexing = DemoIndexing::Live;
    const InputScript* script = nullptr;
    const DemoController* demo_controller = nullptr;
    int timer_phase = 0;
    uint32_t initial_intervals = 1;
    VideoKind video = VideoKind::Digest;
    bool keep_events = true;
    ProductTickObserver* observer = nullptr;  // product driver only
};

class FanoutVideo final : public AppVideoAdapter {
public:
    explicit FanoutVideo(std::vector<AppVideoAdapter*> targets) : t_(std::move(targets)) {}
    void begin_level(std::size_t a, std::size_t b, std::size_t c, const DecodedRoadLevel& l,
                     const TrekArchive& tr, const GameplayVisualAssets& v, const IndexedFrame& f,
                     const GameplayPalette& p) override { for (auto* x : t_) x->begin_level(a, b, c, l, tr, v, f, p); }
    void begin_game_scratch() override { for (auto* x : t_) x->begin_game_scratch(); }
    void reset_dashboard(const GameplayDashboardReset& r) override { for (auto* x : t_) x->reset_dashboard(r); }
    void reset_page() override { for (auto* x : t_) x->reset_page(); }
    void restore_background(const GameplayBackgroundRestore& r) override { for (auto* x : t_) x->restore_background(r); }
    void draw_gravity_indicator(const GameplayGravityIndicator& i) override { for (auto* x : t_) x->draw_gravity_indicator(i); }
    uint16_t select_jump_pose(int16_t v, uint16_t h) override { uint16_t r = 0; for (auto* x : t_) r = x->select_jump_pose(v, h); return r; }
    uint16_t select_turn_pose(uint16_t c) override { uint16_t r = 0; for (auto* x : t_) r = x->select_turn_pose(c); return r; }
    void draw_opening_ship(const GameplayOpeningShip& o) override { for (auto* x : t_) x->draw_opening_ship(o); }
    void palette_transition(GameplayPaletteTransition tr, uint16_t k) override { for (auto* x : t_) x->palette_transition(tr, k); }
    void draw_gameplay_frame(const GameplayState& s, bool st) override { for (auto* x : t_) x->draw_gameplay_frame(s, st); }
    void draw_gameplay_controls(const GameplayState& s) override { for (auto* x : t_) x->draw_gameplay_controls(s); }
    void begin_road_end() override { for (auto* x : t_) x->begin_road_end(); }
    void switch_pages(uint16_t p) override { for (auto* x : t_) x->switch_pages(p); }
    void initialize_completion_screen() override { for (auto* x : t_) x->initialize_completion_screen(); }
    void draw_completion_message(const GameplayCompletionDisplay& d, const char* t) override { for (auto* x : t_) x->draw_completion_message(d, t); }
    void delay_ticks(uint16_t k) override { for (auto* x : t_) x->delay_ticks(k); }

private:
    std::vector<AppVideoAdapter*> t_;
};

// ------------------------------------------------------------- invariants

inline void check_state_invariants(const GameplayState& s, uint64_t tick,
                                   std::vector<std::string>& failures) {
    auto fail = [&](const std::string& what) {
        if (failures.size() < 16)
            failures.push_back("tick " + std::to_string(tick) + ": " + what);
    };
    if (s.fuel > kMaxFuel) fail("fuel " + std::to_string(s.fuel) + " > max");
    if (s.oxygen > kMaxOxy) fail("oxygen " + std::to_string(s.oxygen) + " > max");
    if (static_cast<uint16_t>(s.crash) > static_cast<uint16_t>(CrashType::TunnelMissed))
        fail("crash type out of range");
    if (s.forward_velocity < 0) fail("negative forward velocity");
    if (s.crash == CrashType::None && s.burning_time != 0) fail("burning without crash");
}

// ------------------------------------------------------------- trace host

// Mirror of ProductHost (src/game/app_product.cpp) plus tick observation.
// Keep in sync: the cross-check (verify_cross_check_test) fails otherwise.
class TraceHost {
public:
    TraceHost(const RunConfig& config, AppVideoAdapter& video, TraceAudio& audio,
              RunSummary& out)
        : config_(config), video_(video), audio_(audio), out_(out) {
        cadence_.set_mode(config.cadence);
    }

    void attach(GameplaySession* session) {
        session_ = session;
        last_ct_ = session->computed_time;
    }

    void begin_game_scratch() { video_.begin_game_scratch(); }
    void install_game_input() {}
    void reset_gameplay_dashboard(const GameplayDashboardReset& r) { video_.reset_dashboard(r); }
    void reset_gameplay_video_page() { page_ = 0; video_.reset_page(); }
    void restore_game_background(const GameplayBackgroundRestore& r) { video_.restore_background(r); }
    void draw_gravity_indicator(const GameplayGravityIndicator& i) { video_.draw_gravity_indicator(i); }
    uint16_t select_jump_pose(int16_t v, uint16_t h) { return video_.select_jump_pose(v, h); }
    uint16_t select_turn_pose(uint16_t c) { return video_.select_turn_pose(c); }
    void draw_opening_ship(const GameplayOpeningShip& o) { video_.draw_opening_ship(o); }
    void fade_game_palette(GameplayPaletteTransition t, uint16_t k) { video_.palette_transition(t, k); }
    uint16_t current_gameplay_video_page() const { return page_; }
    void set_gameplay_video_page(uint16_t page) { page_ = page; }
    void switch_pages() {
        page_ = static_cast<uint16_t>(page_ == 0 ? 1 : 0);
        video_.switch_pages(page_);
    }
    void initialize_completion_screen() { video_.initialize_completion_screen(); }
    void draw_completion_message(const GameplayCompletionDisplay& d) {
        video_.draw_completion_message(d, gameplay_completion_text(d.message));
    }
    void delay_ticks(uint16_t ticks) {
        now_ = static_cast<uint16_t>(now_ + ticks);
        audio_.advance_by(ticks);
        video_.delay_ticks(ticks);
    }
    void uninstall_game_input() {}

    uint16_t clock() {
        observe_tick(false);
        if (road_end_reads_ >= 0) {
            if (road_end_reads_ == 0) {
                const uint16_t ticks = video_.road_end_clock_advance(now_);
                now_ = static_cast<uint16_t>(now_ + ticks);
                audio_.advance_by(ticks);
                road_end_reads_ = -1;
            } else {
                --road_end_reads_;
            }
        }
        return now_;
    }

    void set_clock(uint16_t value) {
        if (value == 0 && frames_ != 0) {
            // run_gameplay_road_end: the RoadEnd tick returned without
            // incrementing computed_time; record it now (z already zeroed).
            if (!road_end_mode_) observe_tick(true);
            road_end_mode_ = true;
            video_.begin_road_end();
        }
        now_ = value;
    }

    void center_mouse(uint16_t, uint16_t) {}
    bool pause_key() { return false; }
    bool any_key() { return false; }
    bool escape_key() { return frames_ >= config_.max_frames; }

    void display_frame(const GameplayState& state, bool sticky) {
        video_.draw_gameplay_frame(state, sticky);
        ++frames_;
        if (road_end_mode_) road_end_reads_ = 1;
    }

    void display_controls(const GameplayState& state) {
        uint32_t intervals = 1;
        if (!phase_initialized_) {
            cadence_.set_timer_count(video_.gameplay_timer_count_phase());
            intervals = config_.cadence == ProductFrameCadence::Forged30
                ? video_.initial_gameplay_timer_intervals() : 1u;
            phase_initialized_ = true;
        }
        video_.draw_gameplay_controls(state);
        uint32_t ticks = 0;
        for (uint32_t i = 0; i < intervals; ++i) ticks += cadence_.advance_outer_frame();
        now_ = static_cast<uint16_t>(now_ + ticks);
        audio_.advance_by(ticks);
    }

    InputActions read_controls() {
        InputActions actions;
        uint8_t mask = 0;
        if (config_.demo) {
            const uint32_t x = config_.demo_indexing == DemoIndexing::Live
                ? session_->gameplay.position.x
                : (has_displayed_ ? last_displayed_x_ : kGameplayStart);
            actions = config_.demo_controller->sample(x);
            mask = mask_from_actions(actions);
        } else {
            const uint64_t index = config_.script && config_.script->unit == ScriptUnit::Tick
                ? ticks_ : reads_;
            mask = config_.script ? config_.script->at(index) : 0;
            actions = actions_from_mask(mask);
        }
        current_mask_ = mask;
        ReadEvent e;
        e.ordinal = reads_;
        e.ticks_done = ticks_;
        e.frame = frames_ == 0 ? 0 : frames_ - 1;
        e.mask = mask;
        e.hash = authoritative_hash();
        record_read(e);
        ++reads_;
        return actions;
    }

    bool sound_busy(const GameplayState& state) { return audio_.sound_busy(state); }
    void emit_sfx(const GameplaySfxEmission& e) { audio_.emit_sfx(e); ++sfx_; }

    // Called by the driver from draw_gameplay_frame bookkeeping.
    void note_displayed(const GameplayState& s) {
        last_displayed_x_ = s.position.x;
        has_displayed_ = true;
    }

    uint64_t frames() const { return frames_; }
    uint64_t reads() const { return reads_; }
    uint64_t ticks() const { return ticks_; }
    uint64_t sfx() const { return sfx_; }
    uint64_t trace_digest() const { return trace_.value(); }

private:
    uint64_t authoritative_hash() const {
        StateHashHostTiming t;
        t.clock = now_;
        t.timer_count = static_cast<uint8_t>(cadence_.timer_count());
        t.cadence = static_cast<uint8_t>(config_.cadence);
        t.road_end = road_end_mode_;
        return authoritative_state_hash(*session_, t);
    }

    void observe_tick(bool road_end) {
        if (session_ == nullptr) return;
        const uint16_t ct = session_->computed_time;
        if (!road_end) {
            if (ct == last_ct_) return;
            if (ct != static_cast<uint16_t>(last_ct_ + 1u)) {  // wrap guard reset
                last_ct_ = ct;
                return;
            }
        }
        last_ct_ = ct;
        TickEvent e;
        e.tick = ticks_;
        e.frame = frames_ == 0 ? 0 : frames_ - 1;
        e.mask = current_mask_;
        e.road_end = road_end;
        e.hash = authoritative_hash();
        e.state = session_->gameplay;
        e.on_ground = session_->persistent.on_ground;
        check_state_invariants(e.state, e.tick, out_.invariant_failures);
        trace_.tag(0x51);
        trace_.u64(e.tick); trace_.u64(e.frame); trace_.u8(e.mask);
        trace_.u8(road_end ? 1 : 0); trace_.u64(e.hash);
        if (config_.keep_events) out_.tick_events.push_back(e);
        ++ticks_;
    }

    void record_read(const ReadEvent& e) {
        trace_.tag(0x52);
        trace_.u64(e.ordinal); trace_.u64(e.ticks_done); trace_.u64(e.frame);
        trace_.u8(e.mask); trace_.u64(e.hash);
        out_.read_masks.push_back(e.mask);
        if (config_.keep_events) out_.read_events.push_back(e);
    }

    const RunConfig& config_;
    AppVideoAdapter& video_;
    TraceAudio& audio_;
    RunSummary& out_;
    GameplaySession* session_ = nullptr;
    uint16_t now_ = 0;
    ProductOuterFrameCadence cadence_{};
    bool phase_initialized_ = false;
    uint16_t page_ = 0;
    bool road_end_mode_ = false;
    int road_end_reads_ = -1;
    uint64_t frames_ = 0;
    uint64_t reads_ = 0;
    uint64_t ticks_ = 0;
    uint64_t sfx_ = 0;
    uint16_t last_ct_ = 0;
    uint8_t current_mask_ = 0;
    uint32_t last_displayed_x_ = kGameplayStart;
    bool has_displayed_ = false;
    StateHasher trace_;
};

// ------------------------------------------------------------- drivers

class Engine {
public:
    explicit Engine(const ProductResources& resources, std::optional<DemoController> demo)
        : resources_(resources), demo_(std::move(demo)) {}

    const ProductResources& resources() const { return resources_; }
    const DemoController* demo() const { return demo_ ? &*demo_ : nullptr; }

    bool road_present(std::size_t archive_index) const {
        try {
            (void)resources_.roads().decode(archive_index);
            return true;
        } catch (const std::exception&) {
            return false;
        }
    }

    // Per-tick trace through the TraceHost mirror.
    RunSummary trace(const RunConfig& config) {
        RunSummary out;
        with_video(config, out, [&](AppVideoAdapter& presentation) {
            TraceAudio audio;
            TraceHostVideo tapped(presentation);
            TraceHost host(config, tapped, audio, out);
            tapped.host = &host;
            tapped.timer_phase = config.timer_phase;
            tapped.initial_intervals = config.initial_intervals;

            const std::size_t archive = config.attract
                ? 0u : road_archive_index_for_playable(config.playable_level);
            const std::size_t world = config.attract ? 0u : product_world_for_level(config.playable_level);
            const DecodedRoadLevel level = resources_.roads().decode(archive);
            const GameplayConfig gconfig = product_gameplay_config(level, config.adjust_jumps);
            tapped.begin_level(config.attract ? 0u : config.playable_level, archive, world, level,
                               resources_.trek(), resources_.visuals(),
                               resources_.visuals().base_frame(world),
                               resources_.visuals().palette(level.palette, world));
            GameplayGameRequest request;
            request.final_road = !config.attract && config.playable_level + 1u == kPlayableLevelCount;
            request.video_mode = GameplayVideoMode::VgaLinear;
            request.control_device = config.demo ? GameplayControlDevice::Demo
                                                 : GameplayControlDevice::Keyboard;
            const auto road_word = [&](const RoadCellResult& cell) { return product_road_word(level, cell); };
            const auto max_h = [](uint16_t s) { return kTargetTunnelProfile.maximum(s); };
            const auto min_h = [](uint16_t s) { return kTargetTunnelProfile.minimum(s); };
            const GameplayGameOutcome outcome = run_gameplay_game_parent(
                request, gconfig, host, [&](GameplaySession& session) {
                    session.show_level_only = request.show_level_only;
                    session.show_level_timer = 0;
                    host.attach(&session);
                    return run_gameplay_session(session, gconfig, request.control_device, host,
                                                road_word, max_h, min_h);
                });
            out.exit = exit_name(outcome.result.exit);
            out.crash = outcome.result.target_return_value();
            out.frames = host.frames();
            out.reads = host.reads();
            out.ticks = host.ticks();
            out.sfx = host.sfx();
            out.final_session_hash = session_state_hash(outcome.session);
            out.frame_hashes = tapped.frame_hashes;
            out.trace_digest = host.trace_digest();
            out.sfx_digest = audio.digest();
        });
        finish(out);
        return out;
    }

    // The shipping ProductHost via run_product_level.
    RunSummary product(const RunConfig& config) {
        RunSummary out;
        with_video(config, out, [&](AppVideoAdapter& presentation) {
            TraceAudio audio;
            VideoTap tap(presentation);
            tap.timer_phase = config.timer_phase;
            tap.initial_intervals = config.initial_intervals;
            ProductInput input(config, tap, audio, out);
            ProductRunRequest request;
            request.attract = config.attract;
            request.playable_level = config.playable_level;
            request.maximum_displayed_frames = config.max_frames;
            request.adjust_jumps = config.adjust_jumps;
            request.control_device = config.demo ? GameplayControlDevice::Demo
                                                 : GameplayControlDevice::Keyboard;
            request.frame_cadence = config.cadence;
            request.tick_observer = config.observer;
            const ProductRunResult result = run_product_level(resources_, request, input, tap, audio);
            out.exit = exit_name(result.game.result.exit);
            out.crash = result.game.result.target_return_value();
            out.frames = result.displayed_frames;
            out.reads = result.simulation_ticks;
            out.ticks = audio.advanced;  // ticks scheduled (incl. road-end/delay)
            out.sfx = result.emitted_sfx;
            out.final_session_hash = session_state_hash(result.game.session);
            out.frame_hashes = tap.frame_hashes;
            out.sfx_digest = audio.digest();
            if (audio.events != result.emitted_sfx || tap.frame_hashes.size() != result.displayed_frames)
                out.invariant_failures.push_back("adapter accounting differs from product accounting");
        });
        finish(out);
        return out;
    }

private:
    class TraceHostVideo final : public AppVideoAdapter {
    public:
        explicit TraceHostVideo(AppVideoAdapter& inner) : tap(inner) {}
        TraceHost* host = nullptr;
        VideoTap tap;
        std::vector<uint64_t>& frame_hashes = tap.frame_hashes;
        int timer_phase = 0;
        uint32_t initial_intervals = 1;
        int gameplay_timer_count_phase() const override { return timer_phase; }
        uint32_t initial_gameplay_timer_intervals() const override { return initial_intervals; }
        void begin_level(std::size_t a, std::size_t b, std::size_t c, const DecodedRoadLevel& l,
                         const TrekArchive& t, const GameplayVisualAssets& v, const IndexedFrame& f,
                         const GameplayPalette& p) override { tap.begin_level(a, b, c, l, t, v, f, p); }
        void begin_game_scratch() override { tap.begin_game_scratch(); }
        void reset_dashboard(const GameplayDashboardReset& r) override { tap.reset_dashboard(r); }
        void reset_page() override { tap.reset_page(); }
        void restore_background(const GameplayBackgroundRestore& r) override { tap.restore_background(r); }
        void draw_gravity_indicator(const GameplayGravityIndicator& i) override { tap.draw_gravity_indicator(i); }
        uint16_t select_jump_pose(int16_t v, uint16_t h) override { return tap.select_jump_pose(v, h); }
        uint16_t select_turn_pose(uint16_t c) override { return tap.select_turn_pose(c); }
        void draw_opening_ship(const GameplayOpeningShip& o) override { tap.draw_opening_ship(o); }
        void palette_transition(GameplayPaletteTransition t, uint16_t k) override { tap.palette_transition(t, k); }
        void draw_gameplay_frame(const GameplayState& s, bool st) override {
            host->note_displayed(s);
            tap.draw_gameplay_frame(s, st);
        }
        void draw_gameplay_controls(const GameplayState& s) override { tap.draw_gameplay_controls(s); }
        void begin_road_end() override { tap.begin_road_end(); }
        uint16_t road_end_clock_advance(uint16_t c) const override { return tap.road_end_clock_advance(c); }
        void switch_pages(uint16_t p) override { tap.switch_pages(p); }
        void initialize_completion_screen() override { tap.initialize_completion_screen(); }
        void draw_completion_message(const GameplayCompletionDisplay& d, const char* t) override { tap.draw_completion_message(d, t); }
        void delay_ticks(uint16_t k) override { tap.delay_ticks(k); }
    };

    class ProductInput final : public AppInputAdapter {
    public:
        ProductInput(const RunConfig& c, VideoTap& tap, TraceAudio& audio, RunSummary& out)
            : c_(c), tap_(tap), audio_(audio), out_(out) {}
        InputActions read_actions(std::uint64_t ordinal) override {
            uint8_t mask = 0;
            InputActions a;
            if (c_.demo) {
                // The product input seam carries no state: the only position
                // available is the last displayed one (as in app_sdl.cpp).
                a = c_.demo_controller->sample(tap_.has_displayed ? tap_.last_displayed.position.x
                                                                  : kGameplayStart);
                mask = mask_from_actions(a);
            } else {
                const uint64_t index = c_.script && c_.script->unit == ScriptUnit::Tick
                    ? audio_.advanced - audio_.last_advance : ordinal;
                mask = c_.script ? c_.script->at(index) : 0;
                a = actions_from_mask(mask);
            }
            out_.read_masks.push_back(mask);
            return a;
        }
        InputActions read_actions(std::uint64_t ordinal, const GameplayState& live) override {
            if (c_.demo && c_.demo_indexing == DemoIndexing::Live) {
                const InputActions a = c_.demo_controller->sample(live.position.x);
                out_.read_masks.push_back(mask_from_actions(a));
                return a;
            }
            return read_actions(ordinal);
        }
    private:
        const RunConfig& c_;
        VideoTap& tap_;
        TraceAudio& audio_;
        RunSummary& out_;
    };

    template <typename Body>
    void with_video(const RunConfig& config, RunSummary& out, Body&& body) {
        NullVideo null_video;
        DigestVideo digest;
        FaithfulVideo faithful;
        SceneVideo& scene = scene_for(config.video);
        std::vector<AppVideoAdapter*> targets;
        switch (config.video) {
        case VideoKind::Null: targets = {&null_video}; break;
        case VideoKind::Digest: targets = {&digest}; break;
        case VideoKind::Faithful: targets = {&faithful}; break;
        case VideoKind::Scene: case VideoKind::SceneWide: case VideoKind::SceneNoInterp:
            targets = {&scene}; break;
        case VideoKind::All: targets = {&faithful, &scene, &digest}; break;
        }
        FanoutVideo fan(targets);
        const uint64_t scene_before = scene.digest();
        body(fan);
        if (config.video == VideoKind::Digest || config.video == VideoKind::All)
            out.video_digest = digest.digest();
        if (config.video == VideoKind::Faithful || config.video == VideoKind::All)
            out.pixel_digest = faithful.digest();
        if (scene.digest() != scene_before) out.scene_digest = scene.digest();
    }

    SceneVideo& scene_for(VideoKind kind) {
        ScenePresentationSettings s;
        int slot = 0;
        if (kind == VideoKind::SceneWide) { s.widescreen = true; slot = 1; }
        if (kind == VideoKind::SceneNoInterp) { s.interpolation = false; slot = 2; }
        if (!scenes_[static_cast<std::size_t>(slot)])
            scenes_[static_cast<std::size_t>(slot)] = std::make_unique<SceneVideo>(s);
        return *scenes_[static_cast<std::size_t>(slot)];
    }

    static void finish(RunSummary& out) {
        StateHasher f;
        for (uint64_t h : out.frame_hashes) f.u64(h);
        out.frame_digest = f.value();
        StateHasher r;
        for (uint8_t m : out.read_masks) r.u8(m);
        r.u64(out.read_masks.size());
        out.read_digest = r.value();
    }

    const ProductResources& resources_;
    std::optional<DemoController> demo_;
    std::array<std::unique_ptr<SceneVideo>, 3> scenes_{};
};

// ------------------------------------------------------------- loading

struct LoadedEdition {
    std::string id;
    std::filesystem::path path;
    std::unique_ptr<ProductResources> resources;
    std::optional<DemoController> demo;
};

inline LoadedEdition load_edition(const std::filesystem::path& dir) {
    LoadedEdition e;
    e.path = dir;
    e.id = dir.filename().string();
    auto provider = std::shared_ptr<const AssetProvider>(open_directory_provider(dir));
    ProviderAssetReader reader(provider);
    e.resources = std::make_unique<ProductResources>(ProductResources::load(reader));
    std::vector<uint8_t> demo_bytes;
    if (reader.read_optional("DEMO.REC", demo_bytes))
        e.demo.emplace(DemoRecording::parse(std::move(demo_bytes)));
    return e;
}

inline std::string json_escape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (static_cast<unsigned char>(c) < 0x20) out += ' ';
        else out += c;
    }
    return out;
}

// JSON-lines per-tick trace (SKYROADS_TRACE_V1, docs/accuracy/README.md).
inline void write_trace_jsonl(std::ostream& out, const std::string& header_json,
                              const RunSummary& s) {
    out << header_json << '\n';
    std::size_t r = 0;
    auto emit_read = [&](const ReadEvent& e) {
        out << "{\"k\":\"read\",\"read\":" << e.ordinal << ",\"tick\":" << e.ticks_done
            << ",\"frame\":" << e.frame << ",\"in\":\"" << mask_text(e.mask)
            << "\",\"hash\":\"" << state_hash_hex(e.hash) << "\"}\n";
    };
    for (const TickEvent& t : s.tick_events) {
        while (r < s.read_events.size() && s.read_events[r].ticks_done <= t.tick)
            emit_read(s.read_events[r++]);
        const GameplayState& g = t.state;
        out << "{\"k\":\"tick\",\"tick\":" << t.tick << ",\"frame\":" << t.frame
            << ",\"in\":\"" << mask_text(t.mask) << "\",\"hash\":\"" << state_hash_hex(t.hash)
            << "\",\"x\":" << g.position.x << ",\"y\":" << g.position.y << ",\"z\":" << g.position.z
            << ",\"vx\":" << g.forward_velocity << ",\"ay\":" << g.steering_angle
            << ",\"vz\":" << g.vertical_velocity << ",\"fuel\":" << g.fuel
            << ",\"oxygen\":" << g.oxygen << ",\"crash\":" << static_cast<unsigned>(g.crash)
            << ",\"burning\":" << g.burning_time << ",\"clock\":" << g.clock
            << ",\"on_ground\":" << t.on_ground;
        if (t.road_end) out << ",\"road_end\":true";
        out << "}\n";
    }
    while (r < s.read_events.size()) emit_read(s.read_events[r++]);
    out << "{\"k\":\"end\",\"exit\":\"" << s.exit << "\",\"crash\":" << s.crash
        << ",\"frames\":" << s.frames << ",\"reads\":" << s.reads << ",\"ticks\":" << s.ticks
        << ",\"sfx\":" << s.sfx << ",\"final_session_hash\":\"" << state_hash_hex(s.final_session_hash)
        << "\",\"trace_digest\":\"" << state_hash_hex(s.trace_digest) << "\"}\n";
}

} // namespace skyroads::verify
