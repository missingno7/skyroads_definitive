#include <cstdint>
#include <array>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "product_asset_reader.hpp"
#include "product_input.hpp"
#include "product_intro_pcm.hpp"
#include "product_platform_defaults.hpp"
#include "product_runtime_settings.hpp"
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

void test_runtime_settings() {
    const skyroads::ProductRuntimeSettings desktop_defaults =
        skyroads::product_runtime_defaults(
            skyroads::ProductRuntimePlatform::Desktop);
    const skyroads::ProductRuntimeSettings android_defaults =
        skyroads::product_runtime_defaults(
            skyroads::ProductRuntimePlatform::Android);
    check(
        desktop_defaults.presentation ==
                skyroads::ProductPresentationMode::FaithfulIndexed &&
            !desktop_defaults.widescreen &&
            desktop_defaults.interpolation,
        "desktop runtime defaults remain faithful");
    check(
        android_defaults.presentation ==
                skyroads::ProductPresentationMode::EnhancedGeometry &&
            android_defaults.widescreen &&
            android_defaults.interpolation,
        "Android runtime defaults select enhanced widescreen tweening");
    skyroads::ProductRuntimeSettings settings;
    settings.presentation =
        skyroads::ProductPresentationMode::EnhancedGeometry;
    settings.pixel_aspect = skyroads::ProductPixelAspect::Square;
    settings.widescreen = true;
    settings.interpolation = false;
    settings.frame_limit = skyroads::ProductFrameLimit::Fps144;
    settings.performance_overlay = true;
    settings.stereo = true;
    settings.muted = true;
    const std::vector<uint8_t> encoded =
        skyroads::encode_product_runtime_settings(settings);
    check(
        encoded.size() == skyroads::kProductRuntimeSettingsBytes,
        "runtime settings encoded size");
    const auto decoded =
        skyroads::load_product_runtime_settings(encoded);
    check(
        decoded.accepted() && decoded.value == settings,
        "runtime settings round trip");
    check(
        skyroads::load_product_runtime_settings(nullptr, 0).status ==
            skyroads::ProductRuntimeSettingsStatus::Missing,
        "missing runtime settings default");
    check_throws<std::invalid_argument>(
        [] {
            (void)skyroads::load_product_runtime_settings(nullptr, 1);
        },
        "non-empty null runtime settings");

    std::vector<uint8_t> mutant = encoded;
    mutant[0] = 'X';
    check(
        skyroads::load_product_runtime_settings(mutant).status ==
            skyroads::ProductRuntimeSettingsStatus::BadMagic,
        "runtime settings magic validation");
    mutant = encoded;
    mutant[4] = 3;
    check(
        skyroads::load_product_runtime_settings(mutant).status ==
            skyroads::ProductRuntimeSettingsStatus::UnsupportedVersion,
        "runtime settings version validation");
    mutant = encoded;
    mutant[5] ^= 0x01u;
    check(
        skyroads::load_product_runtime_settings(mutant).status ==
            skyroads::ProductRuntimeSettingsStatus::ChecksumMismatch,
        "runtime settings checksum validation");
    mutant = encoded;
    mutant[6] = 0xFFu;
    check(
        skyroads::load_product_runtime_settings(mutant).status ==
            skyroads::ProductRuntimeSettingsStatus::InvalidFlags,
        "runtime settings reserved flag validation");

    const std::vector<uint8_t> legacy{
        uint8_t{'S'}, uint8_t{'R'}, uint8_t{'P'}, uint8_t{'1'},
        uint8_t{1}, uint8_t{0x08},
        skyroads::product_runtime_settings_v1_checksum(0x08),
        uint8_t{0},
    };
    const auto migrated =
        skyroads::load_product_runtime_settings(legacy);
    check(
        migrated.accepted() && migrated.value.interpolation &&
            migrated.value.frame_limit ==
                skyroads::ProductFrameLimit::Display &&
            !migrated.value.performance_overlay,
        "runtime settings version-one migration");
    check(
        skyroads::product_runtime_settings_or_default(
            decoded, skyroads::ProductRuntimePlatform::Android) == settings,
        "accepted persisted settings override Android defaults");
    const auto invalid = skyroads::load_product_runtime_settings(
        std::vector<uint8_t>{0});
    check(
        skyroads::product_runtime_settings_or_default(
            invalid, skyroads::ProductRuntimePlatform::Android) ==
            android_defaults,
        "invalid runtime settings fall back to Android defaults");
    skyroads::ProductRuntimeSettings oracle_settings = android_defaults;
    skyroads::product_force_oracle_runtime_settings(oracle_settings);
    check(
        oracle_settings.presentation ==
                skyroads::ProductPresentationMode::FaithfulIndexed &&
            !oracle_settings.widescreen &&
            !oracle_settings.interpolation,
        "oracle forcing overrides platform defaults");
    check(
        skyroads::product_frame_limit_hz(
            skyroads::ProductFrameLimit::Display, 165.0) == 165.0 &&
        skyroads::product_frame_limit_hz(
            skyroads::ProductFrameLimit::Fps240, 60.0) == 240.0 &&
        skyroads::product_frame_limit_hz(
            skyroads::ProductFrameLimit::Unrestricted, 60.0) == 0.0,
        "runtime frame-limit policy");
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
    skyroads::FilesystemProductAssetReader reader(directory);
    check(
        !reader.read_required("SPEED.DAT").empty(),
        "filesystem reader required asset");
    std::vector<uint8_t> optional;
    check(
        reader.read_optional("SKYROADS.CFG", optional) &&
            !optional.empty(),
        "filesystem reader optional asset");
    check(
        !reader.read_optional("DOES-NOT-EXIST.DAT", optional) &&
            optional.empty(),
        "filesystem reader missing optional asset");
    check_throws<std::invalid_argument>(
        [&] {
            (void)reader.read_required("../SPEED.DAT");
        },
        "filesystem reader traversal rejection");
    check_throws<std::invalid_argument>(
        [&] {
            (void)reader.read_optional("../SPEED.DAT", optional);
        },
        "filesystem optional traversal rejection");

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

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr
            << "usage: product_platform_test <asset-directory>\n";
        return 2;
    }
    try {
        test_runtime_settings();
        test_semantic_input();
        test_ui_composition();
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
