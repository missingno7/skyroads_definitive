#include "app_product.hpp"

#include <array>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "hud_segment_archive.hpp"
#include "picture_archive.hpp"
#include "product_flow.hpp"
#include "road_run.hpp"

namespace skyroads {
namespace {

class ProductHost {
public:
    ProductHost(
        const ProductRunRequest& request,
        AppInputAdapter& input,
        AppVideoAdapter& video,
        AppAudioAdapter& audio)
        : request_(request),
          input_(input),
          video_(video),
          audio_(audio) {
    }

    void begin_game_scratch() {
        video_.begin_game_scratch();
    }

    void install_game_input() {
        input_installed_ = true;
    }

    void reset_gameplay_dashboard(
        const GameplayDashboardReset& reset) {
        video_.reset_dashboard(reset);
    }

    void reset_gameplay_video_page() {
        page_ = 0;
        video_.reset_page();
    }

    void restore_game_background(
        const GameplayBackgroundRestore& restore) {
        video_.restore_background(restore);
    }

    void draw_gravity_indicator(
        const GameplayGravityIndicator& indicator) {
        video_.draw_gravity_indicator(indicator);
    }

    uint16_t select_jump_pose(
        int16_t vertical_velocity, uint16_t height) {
        return video_.select_jump_pose(
            vertical_velocity, height);
    }

    uint16_t select_turn_pose(
        uint16_t cross_road_coordinate) {
        return video_.select_turn_pose(
            cross_road_coordinate);
    }

    void draw_opening_ship(
        const GameplayOpeningShip& opening) {
        video_.draw_opening_ship(opening);
    }

    void fade_game_palette(
        GameplayPaletteTransition transition,
        uint16_t ticks) {
        video_.palette_transition(transition, ticks);
    }

    uint16_t current_gameplay_video_page() const {
        return page_;
    }

    void set_gameplay_video_page(uint16_t page) {
        page_ = page;
    }

    void switch_pages() {
        page_ = static_cast<uint16_t>(page_ == 0 ? 1 : 0);
        video_.switch_pages(page_);
    }

    void initialize_completion_screen() {
        video_.initialize_completion_screen();
    }

    void draw_completion_message(
        const GameplayCompletionDisplay& display) {
        video_.draw_completion_message(
            display,
            gameplay_completion_text(display.message));
    }

    void delay_ticks(uint16_t ticks) {
        now_ = static_cast<uint16_t>(now_ + ticks);
        audio_.advance_by(ticks);
        video_.delay_ticks(ticks);
    }

    void uninstall_game_input() {
        input_installed_ = false;
    }

    uint16_t clock() {
        if (road_end_clock_reads_before_increment_ >= 0) {
            if (road_end_clock_reads_before_increment_ == 0) {
                // run_gameplay_road_end waits for one timer change.
                now_ = static_cast<uint16_t>(now_ + 1u);
                audio_.advance_by(1);
                road_end_clock_reads_before_increment_ = -1;
            } else {
                --road_end_clock_reads_before_increment_;
            }
        }
        return now_;
    }

    void set_clock(uint16_t value) {
        // run_gameplay_road_end resets the clock after at least one normal
        // frame.  This distinguishes its wait cadence from initial time zero.
        if (value == 0 && displayed_frames_ != 0) {
            road_end_mode_ = true;
            video_.begin_road_end();
        }
        now_ = value;
    }

    void center_mouse(uint16_t x, uint16_t y) {
        input_.center_pointer(x, y);
    }

    bool pause_key() {
        return input_.pause_requested();
    }

    bool any_key() {
        return input_.any_key_pressed();
    }

    bool escape_key() {
        return displayed_frames_ >=
                   request_.maximum_displayed_frames ||
               input_.escape_requested(displayed_frames_);
    }

    void display_frame(
        const GameplayState& state, bool sticky) {
        video_.draw_gameplay_frame(state, sticky);
        ++displayed_frames_;
        if (road_end_mode_) {
            // display_road_end captures one unchanged clock value and then
            // waits for the next deterministic 36 Hz edge.
            road_end_clock_reads_before_increment_ = 1;
        }
    }

    void display_controls(
        const GameplayState& state) {
        video_.draw_gameplay_controls(state);
        // game.c: after drawing, wait until Time changes. On hardware that
        // renders within one tick that is exactly one 36 Hz tick.
        now_ = static_cast<uint16_t>(now_ + 1u);
        audio_.advance_by(1);
    }

    InputActions read_controls() {
        const InputActions actions =
            input_.read_actions(simulation_ticks_);
        ++simulation_ticks_;
        return actions;
    }

    InputActions read_controls(const GameplayState& live) {
        const InputActions actions =
            input_.read_actions(simulation_ticks_, live);
        ++simulation_ticks_;
        return actions;
    }

    bool sound_busy(const GameplayState& state, const GameplaySfxTape& tick) {
        return audio_.sound_busy(state, tick);
    }

    void observe_tick(const InputActions& controls, uint16_t clock,
                      const GameplayTickResult& result) {
        if (request_.tick_observer != nullptr) {
            request_.tick_observer->on_tick(controls, clock, result);
        }
    }

    void emit_sfx(
        const GameplaySfxEmission& emission) {
        audio_.emit_sfx(emission);
        ++emitted_sfx_;
    }

    std::uint64_t displayed_frames() const {
        return displayed_frames_;
    }

    std::uint64_t simulation_ticks() const {
        return simulation_ticks_;
    }

    std::uint64_t emitted_sfx() const {
        return emitted_sfx_;
    }

private:
    const ProductRunRequest& request_;
    AppInputAdapter& input_;
    AppVideoAdapter& video_;
    AppAudioAdapter& audio_;
    uint16_t now_ = 0;
    uint16_t page_ = 0;
    bool input_installed_ = false;
    bool road_end_mode_ = false;
    int road_end_clock_reads_before_increment_ = -1;
    std::uint64_t displayed_frames_ = 0;
    std::uint64_t simulation_ticks_ = 0;
    std::uint64_t emitted_sfx_ = 0;
};

} // namespace

ProductResources ProductResources::load(
    const std::filesystem::path& asset_directory) {
    FilesystemProductAssetReader assets(asset_directory);
    return load(assets);
}

ProductResources ProductResources::load(
    ProductAssetReader& assets) {
    RoadsArchive roads = RoadsArchive::parse(
        assets.read_required("ROADS.LZS"));
    std::array<
        PictureArchive,
        kGameplayWorldCount> worlds;
    std::array<bool, kGameplayWorldCount> world_loaded{};
    for (std::size_t index = 0; index < worlds.size(); ++index) {
        std::vector<uint8_t> bytes;
        if (assets.read_optional(
                "WORLD" + std::to_string(index) + ".LZS", bytes)) {
            worlds[index] = decode_picture_archive(bytes);
            world_loaded[index] = true;
            continue;
        }
        // Demo editions (e.g. the Sony bundle) ship only the worlds their
        // roads use. A missing world is an error only if a present road
        // needs it.
        for (std::size_t level = index * 3u;
             level < index * 3u + 3u && level < kPlayableLevelCount;
             ++level) {
            if (roads.present(road_archive_index_for_playable(level))) {
                throw std::runtime_error(
                    "required product asset is unavailable: WORLD" +
                    std::to_string(index) + ".LZS");
            }
        }
    }
    std::size_t fallback = worlds.size();
    for (std::size_t index = 0; index < worlds.size(); ++index) {
        if (world_loaded[index]) {
            fallback = index;
            break;
        }
    }
    if (fallback == worlds.size()) {
        throw std::runtime_error("distribution contains no WORLD*.LZS");
    }
    for (std::size_t index = 0; index < worlds.size(); ++index) {
        // Unreachable slots reuse this distribution's own first world so
        // the visual asset table stays complete; never another edition's.
        if (!world_loaded[index]) worlds[index] = worlds[fallback];
    }

    GameplayVisualAssets visuals =
        GameplayVisualAssets::create(
            decode_picture_archive(
                assets.read_required("CARS.LZS")),
            decode_picture_archive(
                assets.read_required("DASHBRD.LZS")),
            std::move(worlds),
            decode_hud_segment_archive(
                assets.read_required("SPEED.DAT"),
                34),
            decode_hud_segment_archive(
                assets.read_required("OXY_DISP.DAT"),
                10),
            decode_hud_segment_archive(
                assets.read_required("FUL_DISP.DAT"),
                10));

    return ProductResources(
        std::move(roads),
        TrekArchive::parse(
            assets.read_required("TREKDAT.LZS")),
        std::move(visuals));
}

std::size_t product_world_for_level(
    std::size_t playable_level) {
    if (playable_level >= kPlayableLevelCount) {
        throw std::out_of_range(
            "playable level selector is out of range");
    }
    return playable_level / 3u;
}

GameplayConfig product_gameplay_config(
    const DecodedRoadLevel& level,
    bool adjust_jumps) {
    if (level.rows.size() >
        std::numeric_limits<uint16_t>::max()) {
        throw std::overflow_error(
            "decoded road length exceeds gameplay word range");
    }
    return {
        static_cast<uint16_t>(level.rows.size()),
        level.config.gravity,
        level.config.oxygen_time,
        level.config.fuel_distance,
        adjust_jumps,
    };
}

uint16_t product_road_word(
    const DecodedRoadLevel& level,
    const RoadCellResult& cell) {
    if (!cell.in_range ||
        cell.offset < kRoadTableBase) {
        return 0;
    }
    const uint16_t relative =
        static_cast<uint16_t>(
            cell.offset - kRoadTableBase);
    if ((relative & 1u) != 0) {
        return 0;
    }
    const std::size_t word = relative / 2u;
    const std::size_t row = word / kRoadLanes;
    const std::size_t lane = word % kRoadLanes;
    if (row >= level.rows.size()) {
        return 0;
    }
    return level.rows[row][lane];
}

ProductRunResult run_product_level(
    const ProductResources& resources,
    const ProductRunRequest& request,
    AppInputAdapter& input,
    AppVideoAdapter& video,
    AppAudioAdapter& audio) {
    const std::size_t archive_index =
        request.attract
        ? 0u
        : road_archive_index_for_playable(
              request.playable_level);
    if (resources.roads().level_count() !=
        kPlayableLevelCount + 1u) {
        throw std::runtime_error(
            "product ROADS.LZS does not contain one attract road "
            "and thirty playable roads");
    }

    const std::size_t world =
        request.attract
        ? 0u
        : product_world_for_level(request.playable_level);
    const DecodedRoadLevel level =
        resources.roads().decode(archive_index);
    const GameplayConfig config =
        product_gameplay_config(level, request.adjust_jumps);
    const IndexedFrame bootstrap =
        resources.visuals().base_frame(world);
    const GameplayPalette palette =
        resources.visuals().palette(level.palette, world);
    video.begin_level(
        request.attract ? 0u : request.playable_level,
        archive_index,
        world,
        level,
        resources.trek(),
        resources.visuals(),
        bootstrap,
        palette);

    ProductHost host(request, input, video, audio);
    GameplayGameRequest game_request;
    game_request.final_road =
        !request.attract &&
        request.playable_level + 1u ==
        kPlayableLevelCount;
    game_request.video_mode =
        GameplayVideoMode::VgaLinear;
    game_request.control_device =
        request.control_device;
    game_request.entry_words =
        request.entry_words;
    game_request.show_level_only = request.show_level_only;

    ProductRunResult result;
    result.archive_index = archive_index;
    result.world = world;
    const auto read_road_word =
        [&](const RoadCellResult& cell) {
            return product_road_word(level, cell);
        };
    const auto read_max_tunnel_height =
        [](uint16_t segment) {
            return kTargetTunnelProfile.maximum(segment);
        };
    const auto read_min_tunnel_height =
        [](uint16_t segment) {
            return kTargetTunnelProfile.minimum(segment);
        };
    {
        result.game = run_gameplay_game(
            game_request,
            config,
            host,
            read_road_word,
            read_max_tunnel_height,
            read_min_tunnel_height);
    }
    result.displayed_frames = host.displayed_frames();
    result.simulation_ticks = host.simulation_ticks();
    result.emitted_sfx = host.emitted_sfx();
    return result;
}

namespace {

class InputControls final : public RoadRunControls {
public:
    explicit InputControls(AppInputAdapter& input) : input_(input) {}
    InputActions read(const GameplayState& live) override {
        return input_.read_actions(reads_++, live);
    }
    std::uint64_t reads() const { return reads_; }

private:
    AppInputAdapter& input_;
    std::uint64_t reads_ = 0;
};

RoadRunConfig road_run_config(const ProductRunRequest& request) {
    RoadRunConfig c;
    c.adjust_jumps = request.adjust_jumps;
    c.device = request.control_device;
    c.show_level_only = request.show_level_only;
    c.entry_words = request.entry_words;
    c.sound = request.sound;
    return c;
}

} // namespace

struct ProductRoadDriver::Impl {
    Impl(const ProductResources& resources, const ProductRunRequest& req,
         AppInputAdapter& in, AppVideoAdapter& vid, AppAudioAdapter& aud)
        : request(req),
          archive_index(req.road || req.attract ? 0u : road_archive_index_for_playable(req.playable_level)),
          world(req.road ? req.world : req.attract ? 0u : product_world_for_level(req.playable_level)),
          input(in), video(vid), audio(aud), controls(in),
          run(req.road ? *req.road : resources.roads().decode(archive_index), road_run_config(req),
              req.tick_observer) {
        const DecodedRoadLevel& level = run.level();
        const GameplayVisualAssets& visuals = req.visuals ? *req.visuals : resources.visuals();
        video.begin_level(req.attract ? 0u : req.playable_level, archive_index, world, level,
                          resources.trek(), visuals, visuals.base_frame(world),
                          visuals.palette(level.palette, world));
    }

    void emit(const std::vector<GameplaySfxEmission>& sfx) {
        for (const auto& e : sfx) {
            audio.emit_sfx(e);
            ++emitted_sfx;
        }
    }

    void switch_pages() {
        page = static_cast<std::uint16_t>(page == 0 ? 1 : 0);
        video.switch_pages(page);
    }

    ProductRunRequest request;
    std::size_t archive_index;
    std::size_t world;
    AppInputAdapter& input;
    AppVideoAdapter& video;
    AppAudioAdapter& audio;
    InputControls controls;
    RoadRun run;
    std::uint16_t page = 0;
    std::uint64_t emitted_sfx = 0;
};

ProductRoadDriver::ProductRoadDriver(const ProductResources& resources,
                                     const ProductRunRequest& request,
                                     AppInputAdapter& input, AppVideoAdapter& video,
                                     AppAudioAdapter& audio)
    : impl_(std::make_unique<Impl>(resources, request, input, video, audio)) {}

ProductRoadDriver::~ProductRoadDriver() = default;

const RoadRun& ProductRoadDriver::run() const { return impl_->run; }

// run_gameplay_game_parent, before the session.
void ProductRoadDriver::open() {
    Impl& d = *impl_;
    d.video.begin_game_scratch();
    d.video.reset_dashboard(gameplay_dashboard_reset());
    d.page = 0;
    d.video.reset_page();
    d.video.restore_background(
        gameplay_background_restore(GameplayVideoMode::VgaLinear, GameplayBackgroundTarget::Primary));
    d.video.draw_gravity_indicator({96, 156, gameplay_gravity_indicator_value(d.run.config().gravity), 4});
    const std::uint16_t jump_pose = d.video.select_jump_pose(0, kGameplayGround);
    const std::uint16_t turn_pose = d.video.select_turn_pose(UINT16_C(0x8000));
    d.video.draw_opening_ship({kGameplayScreenCenter, kGameplayOpeningRoadY, kGameplayOpeningScreenZ,
                               gameplay_opening_sprite_index(turn_pose, jump_pose), true, 0,
                               GameplayVideoMode::VgaLinear});
    d.video.palette_transition(GameplayPaletteTransition::FadeIn, kGameplayPaletteFadeTicks);
}

bool ProductRoadDriver::frame(bool escape) {
    Impl& d = *impl_;
    if (d.run.finished()) return false;
    const bool road_end = d.run.phase() == RoadRunPhase::RoadEnd;
    RoadRunFrame shown;
    if (!d.run.begin_frame(escape, shown)) return false;
    d.video.draw_gameplay_frame(shown.state, shown.sticky);
    if (!road_end) {
        // display_controls (presents and waits for the next tick), then
        // the warning edge that follows it.
        d.video.draw_gameplay_controls(shown.state);
        d.audio.advance_by(1);
        d.emit(shown.sfx);
    } else {
        // run_gameplay_road_end: wait for one timer change.
        d.audio.advance_by(1);
    }
    d.switch_pages();
    RoadRunFrame ticks;
    d.run.end_frame(d.controls, ticks);
    d.emit(ticks.sfx);
    if (!road_end && d.run.phase() == RoadRunPhase::RoadEnd) d.video.begin_road_end();
    return true;
}

void ProductRoadDriver::abort() { impl_->run.abort(); }

// run_gameplay_game_parent, after the session.
void ProductRoadDriver::close() {
    Impl& d = *impl_;
    if (d.page != 0) {
        d.page = 0;
        d.switch_pages();
    }
    if (d.run.result().target_return_value() == static_cast<std::uint16_t>(CrashType::None)) {
        const bool final_road = d.request.road
            ? d.request.final_road
            : !d.request.attract && d.request.playable_level + 1u == kPlayableLevelCount;
        const GameplayCompletionDisplay display = gameplay_completion_display(final_road);
        d.video.initialize_completion_screen();
        d.video.draw_completion_message(display, gameplay_completion_text(display.message));
        d.audio.advance_by(kGameplayCompletionDelayTicks);
        d.video.delay_ticks(kGameplayCompletionDelayTicks);
    }
    d.video.palette_transition(GameplayPaletteTransition::FadeOut, kGameplayPaletteFadeTicks);
}

ProductRunResult ProductRoadDriver::result() const {
    const Impl& d = *impl_;
    ProductRunResult r;
    r.archive_index = d.archive_index;
    r.world = d.world;
    r.game.session = d.run.session();
    r.game.result = d.run.result();
    r.displayed_frames = d.run.displayed_frames();
    r.simulation_ticks = d.controls.reads();
    r.emitted_sfx = d.emitted_sfx;
    return r;
}

} // namespace skyroads
