// A game's data as a session uses it: everything decoded from one
// distribution, and the per-installation progress file (SKYROADS.CFG).
#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

#include "app_product.hpp"
#include "demo_controller.hpp"
#include "intro_animation.hpp"
#include "music_archive.hpp"
#include "picture_archive.hpp"
#include "product_config.hpp"
#include "sfx_archive.hpp"

namespace skyroads {
class AssetProvider;
}

namespace shell {

// The original menus' pictures, decoded.
struct ProductUiAssets {
    std::vector<skyroads::PictureArchive> intro;
    std::vector<
        std::vector<skyroads::PicturePaletteColor>>
        intro_palettes;
    std::vector<skyroads::PictureArchive> main_menu;
    std::vector<skyroads::PictureArchive> settings;
    std::vector<skyroads::PictureArchive> help;
    std::vector<skyroads::PictureArchive> level_select;
};

// Everything decoded for one game session.
class ProductContent {
public:
    // A distribution without SFX.SND or INTRO.SND (the 1992 beta used the
    // PC speaker) plays silent stand-ins generated here, never another
    // edition's files.
    static skyroads::SfxArchive load_sfx(const skyroads::AssetProvider& assets, bool* sampled = nullptr);
    static std::vector<uint8_t> load_intro_sample(const skyroads::AssetProvider& assets);

    // `prerelease_demo` selects the 1992 beta's DEMO.REC shape (see
    // EditionProfile::prerelease_demo).
    static ProductContent load(const skyroads::AssetProvider& assets,
                               bool prerelease_demo = false);

    const skyroads::ProductResources& gameplay() const {
        return gameplay_;
    }
    const ProductUiAssets& ui() const { return ui_; }
    const skyroads::SfxArchive& sfx() const { return sfx_; }
    // Whether the distribution has SFX.SND. Without it the release code
    // finds no samples to play and the effects go to the PC speaker.
    bool sampled_sfx() const { return sampled_sfx_; }
    const skyroads::MusicArchive& music() const { return music_; }
    const skyroads::IntroAnimation& animation() const {
        return animation_;
    }
    const std::vector<uint8_t>& intro_sample() const {
        return intro_sample_;
    }
    const skyroads::DemoController& demo() const { return demo_; }

private:
    ProductContent(
        skyroads::ProductResources gameplay,
        ProductUiAssets ui,
        skyroads::SfxArchive sfx,
        skyroads::MusicArchive music,
        skyroads::IntroAnimation animation,
        std::vector<uint8_t> intro_sample,
        skyroads::DemoController demo);

    skyroads::ProductResources gameplay_;
    ProductUiAssets ui_;
    skyroads::SfxArchive sfx_;
    skyroads::MusicArchive music_;
    skyroads::IntroAnimation animation_;
    std::vector<uint8_t> intro_sample_;
    skyroads::DemoController demo_;
    bool sampled_sfx_ = true;
};

// The player's progress in one installation of a game.
class ProductPersistence {
public:
    // `installation` holds per-installation progress (SKYROADS.CFG).
    explicit ProductPersistence(std::filesystem::path installation);

    // The player's progress for this installation. A damaged file is kept
    // as SKYROADS.CFG.corrupt; without a sound one the installation starts
    // from the distribution's own SKYROADS.CFG, never another edition's.
    skyroads::ProductConfig load_config(
        const skyroads::AssetProvider& assets) const;

    void save_config(
        const skyroads::ProductConfig& config) const;

    const std::filesystem::path& directory() const {
        return directory_;
    }

private:
    std::filesystem::path config_path() const;

    std::filesystem::path directory_;
};

} // namespace shell
