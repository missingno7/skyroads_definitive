// Game data for a session: assets, UI pictures, persistence.
#pragma once

#include "options.hpp"

namespace shell {

class SdlAssetReader final
    : public skyroads::ProductAssetReader {
public:
    explicit SdlAssetReader(std::string directory)
        : directory_(std::move(directory)) {}

    std::vector<uint8_t> read_required(
        const std::string& logical_name) override {
        validate_name(logical_name);
        const std::string path = make_path(logical_name);
        SDL_IOStream* stream =
            SDL_IOFromFile(path.c_str(), "rb");
        if (stream == nullptr) {
            throw std::runtime_error(
                "required product asset is unavailable: " +
                path + " (" + SDL_GetError() + ")");
        }
        const Sint64 signed_size = SDL_GetIOSize(stream);
        if (signed_size < 0) {
            const std::string error = SDL_GetError();
            SDL_CloseIO(stream);
            throw std::runtime_error(
                "cannot determine product asset size: " +
                path + " (" + error + ")");
        }
        const std::uint64_t wide_size =
            static_cast<std::uint64_t>(signed_size);
        if (wide_size >
            std::numeric_limits<std::size_t>::max()) {
            SDL_CloseIO(stream);
            throw std::runtime_error(
                "product asset is too large: " + path);
        }
        std::vector<uint8_t> bytes(
            static_cast<std::size_t>(wide_size));
        const std::size_t read =
            bytes.empty()
            ? 0
            : SDL_ReadIO(stream, bytes.data(), bytes.size());
        const bool closed = SDL_CloseIO(stream);
        if (read != bytes.size() || !closed) {
            throw std::runtime_error(
                "cannot read complete product asset: " +
                path + " (" + SDL_GetError() + ")");
        }
        return bytes;
    }

    bool read_optional(
        const std::string& logical_name,
        std::vector<uint8_t>& output) override {
        validate_name(logical_name);
        const std::string path = make_path(logical_name);
        SDL_IOStream* stream =
            SDL_IOFromFile(path.c_str(), "rb");
        if (stream == nullptr) {
            output.clear();
            return false;
        }
        SDL_CloseIO(stream);
        output = read_required(logical_name);
        return true;
    }

private:
    static void validate_name(const std::string& name) {
        if (name.empty() ||
            name.find('/') != std::string::npos ||
            name.find('\\') != std::string::npos ||
            name == "." || name == "..") {
            throw std::invalid_argument(
                "product asset name is not a flat logical name");
        }
    }

    std::string make_path(const std::string& name) const {
        if (directory_.empty()) return name;
        const char last = directory_.back();
        if (last == '/' || last == '\\') {
            return directory_ + name;
        }
        return directory_ + "/" + name;
    }

    std::string directory_;
};

[[maybe_unused]] std::string default_asset_directory() {
#if defined(SKYROADS_PRODUCT_PACKAGED_ASSETS)
    // SDL_IOFromFile transparently resolves a platform asset manager.
    return {};
#else
    const char* base = SDL_GetBasePath();
    if (base == nullptr || *base == '\0') {
        throw std::runtime_error(
            "SDL could not resolve the executable base path");
    }
    return (std::filesystem::path(base) / "assets").string();
#endif
}

// Phones start in the 3D view filling the screen (default_settings).
constexpr bool kPhone =
#if defined(SKYROADS_PRODUCT_DEFAULT_ENHANCED)
    true;
#else
    false;
#endif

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

class ProductContent {
public:
    // A distribution without SFX.SND or INTRO.SND (the 1992 beta used the
    // PC speaker) plays silent stand-ins generated here, never another
    // edition's files.
    static skyroads::SfxArchive load_sfx(skyroads::ProductAssetReader& assets, bool* sampled = nullptr) {
        std::vector<uint8_t> bytes;
        const bool present = assets.read_optional("SFX.SND", bytes);
        if (sampled != nullptr) *sampled = present;
        if (!present) return skyroads::silent_sfx_archive();
        return skyroads::decode_sfx_archive(bytes);
    }

    static std::vector<uint8_t> load_intro_sample(skyroads::ProductAssetReader& assets) {
        std::vector<uint8_t> bytes;
        if (!assets.read_optional("INTRO.SND", bytes)) bytes.assign(32'100u, 0x80u);
        return bytes;
    }

    // `prerelease_demo` selects the 1992 beta's DEMO.REC shape (see
    // EditionProfile::prerelease_demo).
    static ProductContent load(skyroads::ProductAssetReader& assets,
                               bool prerelease_demo = false) {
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
        skyroads::DemoController demo)
        : gameplay_(std::move(gameplay)),
          ui_(std::move(ui)),
          sfx_(std::move(sfx)),
          music_(std::move(music)),
          animation_(std::move(animation)),
          intro_sample_(std::move(intro_sample)),
          demo_(std::move(demo)) {}

    skyroads::ProductResources gameplay_;
    ProductUiAssets ui_;
    skyroads::SfxArchive sfx_;
    skyroads::MusicArchive music_;
    skyroads::IntroAnimation animation_;
    std::vector<uint8_t> intro_sample_;
    skyroads::DemoController demo_;
    bool sampled_sfx_ = true;
};

std::vector<uint8_t> read_optional_file(
    const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return {};
    input.seekg(0, std::ios::end);
    const std::streamoff end = input.tellg();
    if (end < 0) {
        throw std::runtime_error(
            "cannot determine user file size: " + path.string());
    }
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(
        static_cast<std::size_t>(end));
    if (!bytes.empty()) {
        input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!input) {
        throw std::runtime_error(
            "cannot read complete user file: " + path.string());
    }
    return bytes;
}

void write_user_file(
    const std::filesystem::path& path,
    const std::vector<uint8_t>& bytes) {
    std::filesystem::create_directories(path.parent_path());
    const std::filesystem::path temporary =
        path.string() + ".tmp";
    {
        std::ofstream output(
            temporary,
            std::ios::binary | std::ios::trunc);
        if (!output) {
            throw std::runtime_error(
                "cannot create user file: " +
                temporary.string());
        }
        if (!bytes.empty()) {
            output.write(
                reinterpret_cast<const char*>(bytes.data()),
                static_cast<std::streamsize>(bytes.size()));
        }
        if (!output) {
            throw std::runtime_error(
                "cannot write complete user file: " +
                temporary.string());
        }
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error) {
        std::filesystem::remove(path, error);
        error.clear();
        std::filesystem::rename(temporary, path, error);
    }
    if (error) {
        throw std::runtime_error(
            "cannot replace user file: " +
            path.string() + " (" + error.message() + ")");
    }
}

class ProductPersistence {
public:
    // `installation` holds per-installation progress (SKYROADS.CFG).
    explicit ProductPersistence(std::filesystem::path installation)
        : directory_(std::move(installation)) {}

    skyroads::ProductConfig load_config(
        skyroads::ProductAssetReader& assets) const {
        std::vector<uint8_t> bytes =
            read_optional_file(config_path());
        if (bytes.empty()) {
            // First launch of this installation: start from the
            // distribution's own SKYROADS.CFG, never another edition's.
            (void)assets.read_optional(
                "SKYROADS.CFG", bytes);
        }
        const skyroads::ProductConfigLoad load =
            bytes.empty()
            ? skyroads::load_product_config(nullptr, 0)
            : skyroads::load_product_config(bytes);
        return load.accepted()
            ? load.value
            : skyroads::ProductConfig{};
    }

    void save_config(
        const skyroads::ProductConfig& config) const {
        if (directory_.empty()) return;
        write_user_file(
            config_path(),
            skyroads::encode_product_config(config));
    }

    const std::filesystem::path& directory() const {
        return directory_;
    }

private:
    std::filesystem::path config_path() const {
        return directory_ / "SKYROADS.CFG";
    }
    std::filesystem::path directory_;
};

std::filesystem::path user_data_root() {
    char* path = SDL_GetPrefPath("SkyRoadsDefinitive", "SkyRoads");
    if (path == nullptr) {
        fail_sdl("SDL_GetPrefPath");
    }
    std::filesystem::path root = path;
    SDL_free(path);
    return root;
}

} // namespace shell
