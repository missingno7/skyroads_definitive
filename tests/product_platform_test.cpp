#include <cstdint>
#include <array>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "asset_provider.hpp"
#include "product_input.hpp"
#include "product_intro_pcm.hpp"
#include "product_ui.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

template <typename Exception, typename Action>
void check_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const Exception&) {
        return;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << message
                  << " (wrong exception: " << error.what() << ")\n";
        ++failures;
        return;
    }
    std::cerr << "FAIL: " << message << " (no exception)\n";
    ++failures;
}

void test_semantic_input() {
    using skyroads::ProductAction;
    using skyroads::ProductInputSource;
    skyroads::ProductSemanticInput input;
    input.set(
        ProductInputSource::Keyboard,
        ProductAction::Up, true);
    check(
        input.held(ProductAction::Up) &&
            input.consume_pressed(ProductAction::Up) &&
            !input.consume_pressed(ProductAction::Up),
        "semantic input rising edge");
    input.set(
        ProductInputSource::Gamepad,
        ProductAction::Up, true);
    input.set(
        ProductInputSource::Keyboard,
        ProductAction::Up, false);
    check(
        input.held(ProductAction::Up),
        "semantic input source aggregation");
    input.release_source(ProductInputSource::Gamepad);
    check(
        !input.held(ProductAction::Up),
        "semantic input source release");
    input.set(
        ProductInputSource::Replay,
        ProductAction::Left, true);
    input.set(
        ProductInputSource::ReplayMouse,
        ProductAction::Left, false);
    check(
        input.held(ProductAction::Left),
        "replay mouse must not release a held replay keyboard key");
    input.release_source(ProductInputSource::Replay);
    input.release_source(ProductInputSource::ReplayMouse);

    input.set(
        ProductInputSource::Touch,
        ProductAction::Left, true);
    input.set(
        ProductInputSource::Touch,
        ProductAction::Jump, true);
    const skyroads::InputActions gameplay =
        input.gameplay_actions();
    check(
        gameplay.steer == -1 && gameplay.jump,
        "semantic gameplay projection");
    input.clear_edges();
    input.set(
        ProductInputSource::Keyboard,
        ProductAction::Confirm, true);
    const skyroads::ProductTickInput flow =
        input.consume_flow_input();
    check(
        flow.pressed &&
            flow.command == skyroads::ProductFlowInput::Confirm,
        "semantic menu projection");

}

void test_ui_composition() {
    skyroads::PictureArchive archive;
    archive.palette = {{1, 2, 3}, {4, 5, 6}};
    archive.ega_colors = {0, 0};
    skyroads::IndexedPicture picture;
    picture.destination_offset = 321;
    picture.lines = 1;
    picture.line_length = 2;
    picture.pixels = {0, 1};
    archive.pictures.push_back(picture);

    skyroads::ProductUiSurface surface;
    surface.pixels[321] = 77;
    skyroads::product_ui_draw_archive(
        surface, archive, 10, true);
    check(
        surface.pixels[321] == 77 &&
            surface.pixels[322] == 11 &&
            surface.palette[10] ==
                skyroads::PicturePaletteColor{1, 2, 3},
        "indexed UI palette rebase and transparent zero");
    surface.palette[17] = {4, 5, 9};
    surface.palette[18] = {63, 48, 8};
    surface.palette[19] = {63, 63, 63};
    const skyroads::GameplayPalette palette_before_overlay = surface.palette;
    const skyroads::ProductUiOverlayColors overlay =
        skyroads::product_ui_overlay_colors(surface);
    check(
        overlay.background == 17 && overlay.accent == 18 &&
            overlay.foreground == 19,
        "indexed UI overlay palette selection");
    check(
        surface.palette == palette_before_overlay,
        "indexed UI overlay preserves game palette");
    skyroads::product_ui_text(
        surface, 0, 0, "A", overlay.foreground);
    check(
        surface.pixels[1] == overlay.foreground,
        "indexed UI authored font");
    check_throws<std::invalid_argument>(
        [&] {
            skyroads::IndexedPicture malformed = picture;
            malformed.pixels.pop_back();
            skyroads::product_ui_draw_picture(
                surface, malformed, 0);
        },
        "indexed UI pixel count validation");
    check_throws<std::out_of_range>(
        [&] {
            skyroads::product_ui_install_palette(
                surface, archive, 255);
        },
        "indexed UI palette bounds");
}

void test_asset_reader(const std::string& directory) {
    const auto provider = skyroads::open_directory_provider(directory);
    const skyroads::AssetProvider& reader = *provider;
    check(
        !reader.read_required("SPEED.DAT").empty(),
        "directory provider required asset");
    std::vector<uint8_t> optional;
    check(
        reader.read("SKYROADS.CFG", optional) &&
            !optional.empty(),
        "directory provider optional asset");
    check(
        !reader.read("DOES-NOT-EXIST.DAT", optional) &&
            optional.empty(),
        "directory provider missing optional asset");
    check_throws<std::invalid_argument>(
        [&] {
            (void)reader.read_required("../SPEED.DAT");
        },
        "directory provider traversal rejection");
    check_throws<std::invalid_argument>(
        [&] {
            (void)reader.read("../SPEED.DAT", optional);
        },
        "directory provider optional traversal rejection");

    const std::vector<uint8_t> intro =
        reader.read_required("INTRO.SND");
    skyroads::ProductIntroPcmPlayer player(intro);
    player.restart();
    uint64_t digest = UINT64_C(14695981039346656037);
    uint64_t mixed_frames = 0;
    while (player.active()) {
        std::array<skyroads::ProductAudioFrame, 257> frames{};
        const std::size_t mixed =
            player.mix(frames.data(), frames.size());
        mixed_frames += mixed;
        for (std::size_t index = 0; index < mixed; ++index) {
            for (int16_t channel :
                 std::array<int16_t, 2>{
                     frames[index].left,
                     frames[index].right}) {
                const uint16_t word =
                    static_cast<uint16_t>(channel);
                for (unsigned shift = 0; shift < 16; shift += 8) {
                    digest ^= static_cast<uint8_t>(word >> shift);
                    digest *= UINT64_C(1099511628211);
                }
            }
        }
    }
    check(
        mixed_frames == skyroads::kProductIntroOutputFrames &&
            mixed_frames == 255'773u &&
            player.output_frames() == mixed_frames &&
            player.source_cursor() == skyroads::kProductIntroPcmBytes,
        "intro PCM rational output duration");
    check(
        digest == UINT64_C(0x00e9a59b93a6f0dd),
        "intro PCM signed-stereo digest");
    check_throws<std::invalid_argument>(
        [] {
            const std::vector<uint8_t> short_sample(1, 0);
            skyroads::ProductIntroPcmPlayer invalid(short_sample);
        },
        "intro PCM exact source length");
}

} // namespace

// The 1992 beta's tiled GOMENU (backdrop, ten episode tiles, marker) is
// composed into the release layout: one picture, then the marker.
void test_tiled_level_select() {
    auto picture = [](uint16_t w, uint16_t h, uint32_t at, uint8_t value) {
        skyroads::IndexedPicture p;
        p.line_length = w;
        p.lines = h;
        p.destination_offset = static_cast<uint16_t>(at);
        p.pixels.assign(std::size_t(w) * h, value);
        return p;
    };
    std::vector<skyroads::PictureArchive> tiled(3);
    tiled[0].palette.assign(15, {1, 2, 3});
    tiled[0].pictures.push_back(picture(320, 200, 0, 4));
    tiled[1].palette.assign(198, {4, 5, 6});
    for (uint32_t k = 0; k < 10; ++k) {
        skyroads::IndexedPicture tile = picture(160, 39, (k % 5) * 39 * 320 + (k / 5) * 160, 7);
        tile.pixels[0] = 0;  // transparent: the backdrop shows through
        tiled[1].pictures.push_back(tile);
    }
    tiled[2].palette.assign(13, {7, 8, 9});
    tiled[2].pictures.push_back(picture(8, 7, 0, 1));
    const auto composed = skyroads::compose_level_select(tiled);
    check(composed.size() == 2 && composed[0].pictures.size() == 1 &&
              composed[1].pictures.size() == 1 && composed[1].pictures[0].line_length == 8,
          "tiled GOMENU composes into a picture and the marker");
    const auto& px = composed[0].pictures[0].pixels;
    check(px.size() == 64000u && px[0] == 204 && px[1] == 7 && px[160 + 320] == 7,
          "tiles over the backdrop (backdrop palette at 200, tiles at 0)");
    check(composed[0].palette.size() == 215 &&
              composed[0].palette[7] == skyroads::PicturePaletteColor{4, 5, 6} &&
              composed[0].palette[204] == skyroads::PicturePaletteColor{1, 2, 3},
          "composed palette keeps both bands");
    std::vector<skyroads::PictureArchive> release(2);
    release[0].pictures.push_back(picture(320, 200, 0, 1));
    release[1].pictures.push_back(picture(6, 5, 0, 1));
    const auto unchanged = skyroads::compose_level_select(release);
    check(unchanged.size() == 2 && unchanged[1].pictures[0].line_length == 6,
          "a release GOMENU is left unchanged");
}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr
            << "usage: product_platform_test <asset-directory>\n";
        return 2;
    }
    try {
        test_semantic_input();
        test_ui_composition();
        test_tiled_level_select();
        test_asset_reader(argv[1]);
        if (failures != 0) {
            std::cerr << failures
                      << " product platform test(s) failed\n";
            return 1;
        }
        std::cout
            << "PASS product-platform "
            << "settings=versioned input=keyboard+gamepad+touch "
            << "ui=indexed asset_reader=flat "
            << "intro_pcm_frames=255773 "
            << "intro_pcm_digest=00e9a59b93a6f0dd\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr
            << "product_platform_test: "
            << error.what() << '\n';
        return 1;
    }
}
