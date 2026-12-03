#include "game_content.hpp"

#include <SDL3/SDL.h>

#include <exception>
#include <stdexcept>
#include <utility>

#include "asset_provider.hpp"
#include "demo_recording.hpp"
#include "file_io.hpp"
#include "product_ui.hpp"

namespace shell {

skyroads::SfxArchive ProductContent::load_sfx(const skyroads::AssetProvider& assets, bool* sampled) {
    std::vector<uint8_t> bytes;
    const bool present = assets.read("SFX.SND", bytes);
    if (sampled != nullptr) *sampled = present;
    if (!present) return skyroads::silent_sfx_archive();
    return skyroads::decode_sfx_archive(bytes);
}

std::vector<uint8_t> ProductContent::load_intro_sample(const skyroads::AssetProvider& assets) {
    std::vector<uint8_t> bytes;
    if (!assets.read("INTRO.SND", bytes)) bytes.assign(32'100u, 0x80u);
    return bytes;
}

ProductContent ProductContent::load(const skyroads::AssetProvider& assets,
                                    bool prerelease_demo) {
    skyroads::ProductResources gameplay =
        skyroads::ProductResources::load(assets);
    ProductUiAssets ui{
        skyroads::decode_picture_archive_sequence(
            assets.read_required("INTRO.LZS")),
        skyroads::decode_picture_palette_sequence(
            assets.read_required("INTRO.LZS")),
        skyroads::decode_picture_archive_sequence(
            assets.read_required("MAINMENU.LZS")),
        skyroads::decode_picture_archive_sequence(
            assets.read_required("SETMENU.LZS")),
        skyroads::decode_picture_archive_sequence(
            assets.read_required("HELPMENU.LZS")),
        skyroads::compose_level_select(
            skyroads::decode_picture_archive_sequence(
                assets.read_required("GOMENU.LZS"))),
    };
    bool sampled_sfx = false;
    skyroads::SfxArchive sfx = load_sfx(assets, &sampled_sfx);
    skyroads::MusicArchive music =
        skyroads::MusicArchive::parse(
            assets.read_required("MUZAX.LZS"));

    skyroads::IntroAnimation animation =
        skyroads::decode_intro_animation(
            assets.read_required("ANIM.LZS"));
    std::vector<uint8_t> intro_sample = load_intro_sample(assets);
    std::vector<uint8_t> demo_bytes =
        assets.read_required("DEMO.REC");
    if (intro_sample.size() != 32'100u ||
        demo_bytes.empty()) {
        throw std::runtime_error(
            "startup sample/recording shape differs");
    }
    skyroads::DemoController demo(
        prerelease_demo
            ? skyroads::DemoRecording::parse_prerelease(
                  std::move(demo_bytes))
            : skyroads::DemoRecording::parse(
                  std::move(demo_bytes)));
    ProductContent content(
        std::move(gameplay), std::move(ui),
        std::move(sfx), std::move(music),
        std::move(animation), std::move(intro_sample),
        std::move(demo));
    content.sampled_sfx_ = sampled_sfx;
    return content;
}

ProductContent::ProductContent(
    skyroads::ProductResources gameplay,
    ProductUiAssets ui,
    skyroads::SfxArchive sfx,
    skyroads::MusicArchive music,
    skyroads::IntroAnimation animation,
    std::vector<uint8_t> intro_sample,
    skyroads::DemoController demo)
    : gameplay_(std::move(gameplay)),
      ui_(std::move(ui)),
      sfx_(std::move(sfx)),
      music_(std::move(music)),
      animation_(std::move(animation)),
      intro_sample_(std::move(intro_sample)),
      demo_(std::move(demo)) {}

ProductPersistence::ProductPersistence(std::filesystem::path installation)
    : directory_(std::move(installation)) {}

skyroads::ProductConfig ProductPersistence::load_config(
    const skyroads::AssetProvider& assets) const {
    if (!directory_.empty()) {
        if (const auto stored = skyroads::read_file_if_exists(config_path())) {
            const skyroads::ProductConfigLoad load = skyroads::load_product_config(*stored);
            if (load.accepted()) return load.value;
            SDL_Log("SKYROADS.CFG in %s is damaged; kept as SKYROADS.CFG.corrupt",
                    skyroads::path_utf8(directory_).c_str());
            (void)skyroads::set_aside_corrupt(config_path());
        }
    }
    std::vector<uint8_t> bytes;
    if (assets.read("SKYROADS.CFG", bytes)) {
        const skyroads::ProductConfigLoad load = skyroads::load_product_config(bytes);
        if (load.accepted()) return load.value;
    }
    return skyroads::ProductConfig{};
}

void ProductPersistence::save_config(
    const skyroads::ProductConfig& config) const {
    if (directory_.empty()) return;
    // Progress that cannot be written stays in memory for this
    // session; the game goes on.
    try {
        skyroads::write_file_atomic(
            config_path(),
            skyroads::encode_product_config(config));
    } catch (const std::exception& error) {
        SDL_Log("progress not saved: %s", error.what());
    }
}

std::filesystem::path ProductPersistence::config_path() const {
    return directory_ / "SKYROADS.CFG";
}

} // namespace shell
