#include "gameplay_picture.hpp"

#include <algorithm>
#include <array>

#include "app_product.hpp"
#include "car_inside_tunnel.hpp"
#include "dashboard_extension.hpp"
#include "hash.hpp"
#include "product_presentation.hpp"
#include "tunnel_profile.hpp"

namespace skyroads {

std::vector<std::uint8_t> serialize_road(const DecodedRoadLevel& level) {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(level.decoded_byte_count());
    for (const RoadRow& row : level.rows) {
        for (std::uint16_t word : row) {
            bytes.push_back(static_cast<std::uint8_t>(word));
            bytes.push_back(static_cast<std::uint8_t>(word >> 8));
        }
    }
    return bytes;
}

namespace {

void set_native_billboard_positions(FaithfulFrameResult& result, int screen_x, std::uint16_t screen_z,
                                    std::uint16_t shadow_height) {
    result.native_ship_x = static_cast<float>(screen_x - kFaithfulMinX);
    result.native_ship_y = static_cast<float>(kFaithfulMaxZ - static_cast<int>(screen_z));
    result.native_shadow_x = result.native_ship_x;
    result.native_shadow_y = result.native_ship_y +
        static_cast<float>(kFaithfulCarHeight - kFaithfulShadowZDifference + shadow_height);
}

// Columns generated on each side of the widescreen cockpit: enough for a
// 32:9 display (and a little more; wider views repeat the outer column).
constexpr int kCockpitExtension = 400;

std::shared_ptr<const WideCockpit> make_wide_cockpit(const GameplayVisualAssets& visuals) {
    const PictureArchive& dash = visuals.dashboard();
    const WideDashboard wide = extend_dashboard(dash.pictures.front(), dash.palette, kCockpitExtension);
    auto cockpit = std::make_shared<WideCockpit>();
    cockpit->width = wide.width();
    cockpit->indices.assign(std::size_t(cockpit->width) * kFaithfulHeight, 0);
    cockpit->mask.assign(cockpit->indices.size(), 0);
    const int first_row = int(kFaithfulHeight) - kDashboardRows;  // 129
    for (int y = 0; y < kDashboardRows; ++y) {
        for (int x = 0; x < cockpit->width; ++x) {
            const std::uint8_t local = wide.at(x, y);
            const std::size_t at = std::size_t(first_row + y) * std::size_t(cockpit->width) + std::size_t(x);
            // As the original: the top rows are open where the picture has
            // index zero; from row 138 down the cockpit is solid.
            const bool solid = first_row + y >= int(kFaithfulDashboardY);
            if (local != 0) cockpit->indices[at] = std::uint8_t(local + kDashboardPaletteBase);
            cockpit->mask[at] = (local != 0 || solid) ? 1 : 0;
        }
    }
    return cockpit;
}

} // namespace

void GameplayPicture::begin_level(std::size_t playable_level, std::size_t world,
                                  const DecodedRoadLevel& level, const TrekArchive& trek,
                                  const GameplayVisualAssets& visuals, const GameplayPalette& palette) {
    playable_level_ = playable_level;
    world_ = world;
    level_ = level;
    trek_ = &trek;
    visuals_ = &visuals;
    presentation_ = {};
    whole_next_ = false;
    road_bytes_ = serialize_road(level_);
    config_ = product_gameplay_config(level_, true);
    geometry_ = DecodedLevelGeometry::decode(level_, playable_level_);
    mesh_ = build_product_scene_mesh(geometry_);
    scene_builder_ = std::make_unique<GameplaySceneBuilder>(geometry_, palette, config_);
    layers_.reset();
    // The widescreen cockpit depends only on the dashboard: built once per game.
    const PictureArchive& dash = visuals.dashboard();
    std::uint32_t key = crc32(dash.pictures.front().pixels);
    for (const auto& c : dash.palette) {
        const std::uint8_t rgb[3] = {c.red, c.green, c.blue};
        key = crc32(rgb, 3, key);
    }
    if (!wide_cockpit_ || key != wide_cockpit_key_) {
        wide_cockpit_ = make_wide_cockpit(visuals);
        wide_cockpit_key_ = key;
    }
    previous_scene_.reset();
    current_scene_.reset();
    has_ship_position_ = false;
    scene_tick_ = 0;
}

std::uint16_t GameplayPicture::jump_pose(std::int16_t vertical_velocity, std::uint16_t height) {
    constexpr std::int16_t threshold = 355;
    if (vertical_velocity <= -threshold || height < kGameplayGround) return 2;
    if (vertical_velocity >= threshold) return 1;
    return 0;
}

std::uint16_t GameplayPicture::turn_pose(std::uint16_t cross) {
    const int pixel = static_cast<int>(cross / 128u);
    const int raw = (pixel - 95) / 46;
    return static_cast<std::uint16_t>(std::clamp(raw, 0, 6));
}

bool GameplayPicture::inside_tunnel(const GameplayState& state) const {
    const CarInsideTunnelInput input{
        static_cast<std::uint16_t>(state.position.x),
        static_cast<std::uint16_t>(state.position.x >> 16),
        state.position.y,
        state.position.z,
    };
    return car_inside_tunnel(
               input, [&](const RoadCellResult& cell) { return product_road_word(level_, cell); },
               [](std::uint16_t segment) {
                   return CarInsideTunnelClipBounds{kTargetTunnelProfile.minimum(segment),
                                                    kTargetTunnelProfile.maximum(segment)};
               })
        .inside_tunnel;
}

std::uint16_t GameplayPicture::surface_height(const GameplayState& state, std::uint16_t cross,
                                              bool inside) const {
    const RoadCellResult cell = road_cell_offset(static_cast<std::uint16_t>(state.position.x),
                                                 static_cast<std::uint16_t>(state.position.x >> 16), cross);
    const std::uint16_t word = product_road_word(level_, cell);
    const std::uint16_t kind = static_cast<std::uint16_t>((word >> 8) & 0x0Fu);
    if (kind != 0 && !inside) {
        if (kind == 1) return 0;
        return kind >= 4 ? kGameplayDoubleRoof : kGameplayRoof;
    }
    return (word & 0x000Fu) != 0 ? kGameplayGround : 0;
}

std::size_t GameplayPicture::ship_frame(const GameplayState& state, bool inside,
                                        std::uint16_t& screen_height) const {
    if (state.burning_time != 0) {
        const std::uint16_t explosion = static_cast<std::uint16_t>(state.burning_time / 3u);
        if (explosion >= 14) {
            screen_height = 0;
            return 0;
        }
        return explosion;
    }
    constexpr std::array<std::uint16_t, 4> animation{{0, 1, 2, 1}};
    const std::uint16_t turn = turn_pose(state.position.y);
    const std::uint16_t jump = inside ? 0 : jump_pose(state.vertical_velocity, state.position.z);
    const std::uint16_t phase =
        state.crash == CrashType::FuelOut ? 0 : animation[(state.clock / 2u) % animation.size()];
    return static_cast<std::size_t>(14u + 3u * (turn * 3u + jump) + phase);
}

FaithfulFrameResult GameplayPicture::render_opening(const GameplayOpeningShip& opening) {
    IndexedFrame frame = visuals_->base_frame(world_);
    const GameplayPalette palette = visuals_->palette(level_.palette, world_);
    const IndexedShipFrame ship = visuals_->ship_frame(opening.sprite_index);
    const FaithfulVideoInput video{
        opening.screen_x,
        opening.screen_y,
        opening.screen_z,
        0,
        true,
        frame.data(),
        kFaithfulVideoBytes,
        {road_bytes_.data(), road_bytes_.size(), 0},
        ship.pixels.data(),
        ship.pixels.size(),
    };
    const FaithfulVideoResult playfield = render_faithful_video_presented(*trek_, video, presentation_);
    std::copy(playfield.pixels.begin(), playfield.pixels.end(), frame.begin());
    faithful_frame_detail::draw_number(
        frame, 96, 156,
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(level_.config.gravity - std::uint16_t{3}) *
                                   std::uint16_t{100}),
        4);
    FaithfulFrameResult result;
    result.pixels = frame;
    result.palette = palette;
    result.playfield = playfield;
    result.ship_frame = opening.sprite_index;
    set_native_billboard_positions(result, static_cast<int>(opening.screen_x), opening.screen_z, 0);
    commit_faithful_presented_frame(presentation_, result.pixels);
    return result;
}

GameplayPicture::ShipPlacement GameplayPicture::place_ship(const GameplayState& state, bool sticky) const {
    const bool inside = inside_tunnel(state);
    const std::uint16_t display_height =
        static_cast<std::uint16_t>(state.position.z - (sticky ? std::uint16_t{128} : std::uint16_t{0}));
    ShipPlacement p;
    p.screen_height = static_cast<std::uint16_t>(display_height / 128u);
    p.frame = ship_frame(state, inside, p.screen_height);
    p.parked = state.burning_time / 3u >= 14u;
    constexpr std::array<int, 7> hotspots{{-1, -1, -1, 0, 1, 2, 4}};
    const std::uint16_t turn = turn_pose(state.position.y);
    p.screen_x = static_cast<int>(state.position.y / 128u) + hotspots[turn];
    p.x = static_cast<float>(p.screen_x - kFaithfulMinX);
    p.y = static_cast<float>(kFaithfulMaxZ - static_cast<int>(p.screen_height));
    return p;
}

void GameplayPicture::update_ghost(const GameplayState& player) {
    ProductEnhancedRasterLayers& layers = *layers_;
    layers.ghost_visible = false;
    if (ghost_ == nullptr) {
        ghost_was_visible_ = false;
        return;
    }
    // Its distance ahead of the player in road rows: the camera depth the
    // renderer places the player's ship at is 0.
    const float depth = static_cast<float>(
        (static_cast<double>(ghost_->position.x) - static_cast<double>(player.position.x)) /
        kSceneForwardUnitsPerRow);
    const ProductRecoveredProjection lens{};
    // Too close behind (it would fill the view) or beyond the horizon.
    if (depth < lens.near_clip + 0.7f || depth > lens.vanishing_depth - 0.35f) {
        ghost_was_visible_ = false;
        return;
    }
    const auto lens_scale = [&](float d) {
        return lens.lens_gain * std::max(lens.vanishing_depth - d, 0.0f) / std::max(d + lens.near_bias, 0.05f);
    };
    const float scale = lens_scale(depth) / lens_scale(0.0f);
    // The ghost's own original placement (as if beside the player), then
    // moved to its distance: the lens maps depth 0 to depth d as a scaling
    // about the vanishing point (160, horizon). Anchored at the sprite's
    // bottom centre, where it meets the road.
    const ShipPlacement at = place_ship(*ghost_, ghost_sticky_);
    if (at.parked) {
        ghost_was_visible_ = false;
        return;
    }
    const float w = static_cast<float>(kFaithfulCarWidth);
    const float h = static_cast<float>(kFaithfulCarHeight);
    const float foot_x = 160.0f + (at.x + w * 0.5f - 160.0f) * scale;
    const float foot_y = lens.horizon_y + (at.y + h - lens.horizon_y) * scale;
    layers.ghost_pixels = visuals_->ship_raster(at.frame);
    layers.ghost_visible = std::any_of(layers.ghost_pixels.begin(), layers.ghost_pixels.end(),
                                       [](std::uint8_t pixel) { return pixel != 0; });
    const ProductEnhancedRasterLayers::GhostBillboard now{foot_x - w * 0.5f * scale, foot_y - h * scale, scale,
                                                          depth};
    // (make_layers starts the layers afresh each frame, so the last
    // position is kept here.)
    layers.previous_ghost = ghost_was_visible_ ? ghost_last_ : now;
    layers.current_ghost = now;
    ghost_last_ = now;
    ghost_was_visible_ = layers.ghost_visible;
}

FaithfulFrameResult GameplayPicture::render_state(const GameplayState& state, bool sticky) {
    const bool inside = inside_tunnel(state);
    const ShipPlacement placement = place_ship(state, sticky);
    std::uint16_t screen_height = placement.screen_height;
    const std::size_t car = placement.frame;
    const int screen_x = placement.screen_x;
    const std::uint16_t left = static_cast<std::uint16_t>(state.position.y - 7u * 128u);
    const std::uint16_t right = static_cast<std::uint16_t>(state.position.y + 7u * 128u);
    const std::uint16_t surface =
        std::max(surface_height(state, left, inside), surface_height(state, right, inside));
    const std::uint16_t shadow =
        state.burning_time != 0
            ? UINT16_C(0x7FFF)
            : static_cast<std::uint16_t>(static_cast<std::uint16_t>(state.position.z - surface) / 128u);

    FaithfulFrameInput input;
    input.world = world_;
    input.road_palette = level_.palette;
    input.screen_x = static_cast<std::uint16_t>(std::clamp(screen_x, 0, 65535));
    input.road_phase = static_cast<std::uint16_t>(state.position.x / UINT32_C(0x2000));
    input.screen_z = screen_height;
    input.shadow_height = shadow;
    input.all_screen = whole_next_;
    whole_next_ = false;
    input.road = {road_bytes_.data(), road_bytes_.size(), 0};
    input.ship_frame = car;
    input.hud = hud_for(state);
    FaithfulFrameResult result = render_faithful_frame_presented(*trek_, *visuals_, input, presentation_);
    set_native_billboard_positions(result, screen_x, screen_height, shadow);
    commit_faithful_presented_frame(presentation_, result.pixels);
    return result;
}

FaithfulHudState GameplayPicture::hud_for(const GameplayState& state) const {
    FaithfulHudState hud;
    hud.forward_velocity = state.forward_velocity;
    hud.jump_velocity_adjustment = state.jump_velocity_adjustment;
    hud.oxygen = state.oxygen;
    hud.fuel = state.fuel;
    hud.track_position = state.position.x;
    hud.road_length = static_cast<std::uint16_t>(level_.rows.size());
    hud.gravity = level_.config.gravity;
    hud.current_jump_adjusted = state.current_jump_adjusted;
    hud.crash = state.crash;
    hud.clock = state.clock;
    return hud;
}

void GameplayPicture::advance_dashboard(const GameplayState& state) {
    advance_faithful_dashboard(*visuals_, hud_for(state), presentation_);
}

void GameplayPicture::make_layers(const FaithfulFrameResult& frame, ProductEnhancedRasterLayers& layers) const {
    layers = {};
    layers.background = visuals_->world_frame(world_);
    layers.foreground = frame.pixels;
    layers.wide_cockpit = wide_cockpit_;

    // DASHBRD starts at row 129. Its first nine rows use the asset's local
    // index zero as a colour key over the world; below row 138 the cockpit
    // has an opaque black backing. Never infer this alpha from the
    // already-composited WORLD or VGA frame.
    const IndexedPicture& dashboard = visuals_->dashboard().pictures.front();
    for (std::size_t y = 129; y < kFaithfulHeight; ++y) {
        for (std::size_t x = 0; x < kFaithfulWidth; ++x) {
            const std::size_t at = y * kFaithfulWidth + x;
            const std::size_t source = (y - 129u) * kFaithfulWidth + x;
            if (y >= kFaithfulDashboardY || dashboard.pixels[source] != 0) layers.cockpit_mask[at] = 1;
        }
    }

    // Keep the enhanced ship as the compact, native CARS.LZS sprite. Its
    // original frame remains discrete, while the renderer places the
    // billboard at an independently interpolated position and lets the
    // native terrain depth buffer handle tunnel occlusion.
    layers.ship_pixels = visuals_->ship_raster(frame.ship_frame);
    layers.ship_visible = std::any_of(layers.ship_pixels.begin(), layers.ship_pixels.end(),
                                      [](std::uint8_t pixel) { return pixel != 0; });

    // 33FD is the exact 29x9 shadow admission stencil. Preserve that compact
    // shape and let the GPU darken the native road below it. Sampling
    // frame.pixels here would leak ship colours whenever the shadow and ship
    // rectangles overlap.
    for (std::size_t row = 0; row < kFaithfulShadowHeight; ++row) {
        for (std::size_t column = 0; column < kFaithfulCarWidth; ++column) {
            const std::size_t mask_at = (kFaithfulCarHeight + row) * kFaithfulCarWidth + column;
            if (frame.playfield.car_mask[mask_at] == 2) {
                layers.shadow_pixels[row * kFaithfulCarWidth + column] = 1;
            }
        }
    }
    layers.shadow_visible = std::any_of(layers.shadow_pixels.begin(), layers.shadow_pixels.end(),
                                        [](std::uint8_t pixel) { return pixel != 0; });
}

void GameplayPicture::update_enhanced(const GameplayState& state, const FaithfulFrameResult& frame,
                                      bool sticky, std::uint16_t visible_page) {
    if (!layers_) layers_ = std::make_unique<ProductEnhancedRasterLayers>();
    make_layers(frame, *layers_);
    const float now[4] = {frame.native_ship_x, frame.native_ship_y, frame.native_shadow_x,
                          frame.native_shadow_y};
    if (!has_ship_position_) {
        ship_x_[1] = now[0];
        ship_y_[1] = now[1];
        shadow_x_[1] = now[2];
        shadow_y_[1] = now[3];
        has_ship_position_ = true;
    }
    ship_x_[0] = ship_x_[1];
    ship_y_[0] = ship_y_[1];
    shadow_x_[0] = shadow_x_[1];
    shadow_y_[0] = shadow_y_[1];
    ship_x_[1] = now[0];
    ship_y_[1] = now[1];
    shadow_x_[1] = now[2];
    shadow_y_[1] = now[3];
    layers_->previous_ship_x = ship_x_[0];
    layers_->previous_ship_y = ship_y_[0];
    layers_->current_ship_x = ship_x_[1];
    layers_->current_ship_y = ship_y_[1];
    update_ghost(state);
    layers_->previous_shadow_x = shadow_x_[0];
    layers_->previous_shadow_y = shadow_y_[0];
    layers_->current_shadow_x = shadow_x_[1];
    layers_->current_shadow_y = shadow_y_[1];
    if (place_ship(state, sticky).parked) {
        // Faithfully it lies under the dashboard; the 3D view would slide it
        // there from the last explosion frame in plain sight. The ship comes
        // back (a replay seek) at its own place, not sliding from here.
        layers_->ship_visible = false;
        has_ship_position_ = false;
    }

    GameplayPersistent presentation_persistent{};
    presentation_persistent.on_ground = state.position.z <= kGameplayGround ? 1u : 0u;
    presentation_persistent.sticky = sticky ? 1u : 0u;
    SceneTransition transition;
    transition.visible_page = visible_page;
    const GameplayScene next = scene_builder_->build(state, presentation_persistent, scene_tick_++, transition);
    previous_scene_ = current_scene_ ? *current_scene_ : next;
    current_scene_ = next;
}

} // namespace skyroads
