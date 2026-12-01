// Single interactive SDL3/OpenGL ES product shell.

#include "app_product.hpp"
#include "android_touch_controls.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <GLES3/gl3.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "asset_provider.hpp"
#include "car_inside_tunnel.hpp"
#include "pack.hpp"
#include "png.hpp"
#include "world_picture.hpp"
#include "hash.hpp"
#include "edition.hpp"
#include "editor_document.hpp"
#include "editor_view.hpp"
#include "road_format.hpp"
#include "library.hpp"
#include "library_view.hpp"
#include "road_stats.hpp"
#include "run_library.hpp"
#include "menu_view.hpp"
#include "background_chooser.hpp"
#include "picture_grid.hpp"
#include "replay_bar.hpp"
#include "replay_playback.hpp"
#include "settings_view.hpp"
#include "ui_canvas.hpp"
#include "demo_controller.hpp"
#include "faithful_frame.hpp"
#include "gameplay_audio.hpp"
#include "gameplay_completion_raster.hpp"
#include "gameplay_picture.hpp"
#include "gameplay_scene.hpp"
#include "intro_animation.hpp"
#include "music_archive.hpp"
#include "picture_archive.hpp"
#include "product_flow.hpp"
#include "product_input.hpp"
#include "product_intro_pcm.hpp"
#include "product_music_mixer.hpp"
#include "product_platform_defaults.hpp"
#include "product_presentation.hpp"
#include "product_runtime_settings.hpp"
#include "product_scene_mesh.hpp"
#include "product_ui.hpp"
#include "sdl_gles3_api.hpp"
#include "sfx_archive.hpp"


namespace {

using skyroads::ProductAction;
using skyroads::ProductInputSource;

[[noreturn]] void fail_sdl(const std::string& operation) {
    throw std::runtime_error(
        operation + " failed: " + SDL_GetError());
}

void trace(const char* message) {
    if (std::getenv("SKYROADS_TRACE") != nullptr) {
        std::cerr << "skyroads-trace: "
                  << message << std::endl;
    }
}

void trace_song(const char* phase, std::size_t song) {
    if (std::getenv("SKYROADS_TRACE") != nullptr) {
        std::cerr << "skyroads-trace: music-" << phase
                  << " song=" << song << std::endl;
    }
}

std::uint64_t parse_unsigned(
    const std::string& text, const char* option) {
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

struct ProductOptions {
    std::string asset_directory;
    std::string game;                    // library id, profile id or path
    std::vector<std::string> library_dirs;
    std::size_t start_road = 0;          // 1..30, 0 = normal intro flow
    bool list_games = false;
    std::uint64_t smoke_frames = 0;
    std::size_t smoke_level = 0;
    bool hidden = false;
    bool no_audio = false;
    bool force_enhanced = false;
    bool force_faithful = false;
    bool force_no_interpolation = false;
    bool force_no_performance_overlay = false;
    bool original_resolution = false;
    bool force_no_widescreen = false;
    bool force_vga_aspect = false;
    std::string capture_frame;
    std::uint64_t capture_after = 0;  // presents to skip before capturing
    int window_width = 0;             // --window-size: initial window size
    int window_height = 0;
    bool playtest = false;            // editor playtest: no stats
    std::string replay_file;          // --replay: watch a .srrun
    std::shared_ptr<const skyroads::RunRecord> replay;  // launcher: watch this run
    std::shared_ptr<const skyroads::Pack> pack;          // play this pack (start_road: its map, 1-based)
    // The pack's backgrounds that aren't the base game's own worlds, by map id.
    std::map<std::string, skyroads::PictureArchive> pack_pictures;
    std::string edit_game;            // --edit: open the track editor directly
    float crt = 0.0f;                  // optional CRT filter strength
};

void print_usage(const char* executable) {
    std::cout
        << "usage: " << executable
        << " [--assets <directory>] [--hidden] [--no-audio]\n"
           "       "
        << executable
        << " --smoke-frames N [--smoke-level 1..30]"
           " [--assets <directory>] [--hidden] [--no-audio]\n";
    std::cout
        << "\nWithout smoke options, boots the product-owned intro and menus.\n"
           "F1/Start opens the central presentation/audio settings overlay.\n"
           "\nLibrary options:\n"
           "  --library <dir|zip>   add a game library location (repeatable)\n"
           "  --list-games          print the discovered library and exit\n"
           "  --game <id|profile|path>  bypass the launcher and start that game\n"
           "  --road N              start road N directly (1..30)\n"
           "  --replay FILE         watch a recorded run (.srrun)\n"
           "  --assets <dir|zip>    play one distribution directly\n"
           "  --edit <id|profile|path>  open the track editor on that game\n"
           "  --crt                 optional CRT scanline filter (presentation only)\n"
           "  --window-size WxH     initial window size\n";
}

ProductOptions parse_options(int argc, char** argv) {
    ProductOptions result;
    for (int index = 1; index < argc; ++index) {
        const std::string option = argv[index];
        if (option == "--help" || option == "-h") {
            print_usage(argv[0]);
            std::exit(0);
        }
        if (option == "--edit" && index + 1 < argc) {
            result.edit_game = argv[++index];
            continue;
        }
        if (option == "--crt") {
            result.crt = 0.7f;
            continue;
        }
        if (option == "--window-size" && index + 1 < argc) {
            const std::string size = argv[++index];
            const auto x = size.find('x');
            if (x == std::string::npos) throw std::invalid_argument("--window-size takes WIDTHxHEIGHT");
            result.window_width = std::stoi(size.substr(0, x));
            result.window_height = std::stoi(size.substr(x + 1));
            if (result.window_width < 320 || result.window_height < 200) {
                throw std::out_of_range("--window-size must be at least 320x200");
            }
            continue;
        }
        if (option == "--capture-after" && index + 1 < argc) {
            result.capture_after = parse_unsigned(argv[++index], "--capture-after");
            continue;
        }
        if (option == "--replay" && index + 1 < argc) {
            result.replay_file = argv[++index];
            continue;
        }
        if (option == "--list-games") {
            result.list_games = true;
            continue;
        }
        if ((option == "--game" || option == "--library" ||
             option == "--road") && index + 1 < argc) {
            const std::string value = argv[++index];
            if (option == "--game") {
                result.game = value;
            } else if (option == "--library") {
                result.library_dirs.push_back(value);
            } else {
                const std::uint64_t road = parse_unsigned(value, "--road");
                if (road < 1 || road > skyroads::kPlayableLevelCount) {
                    throw std::out_of_range("--road must be between 1 and 30");
                }
                result.start_road = static_cast<std::size_t>(road);
            }
            continue;
        }
        if (option == "--hidden") {
            result.hidden = true;
            continue;
        }
        if (option == "--no-audio") {
            result.no_audio = true;
            continue;
        }
        if (option == "--enhanced") {
            result.force_enhanced = true;
            continue;
        }
        if (option == "--faithful") {
            result.force_faithful = true;
            continue;
        }
        if (option == "--no-interpolation") {
            result.force_no_interpolation = true;
            continue;
        }
        if (option == "--no-performance-overlay") {
            result.force_no_performance_overlay = true;
            continue;
        }
        if (option == "--original-resolution") {
            result.original_resolution = true;
            continue;
        }
        if (option == "--no-widescreen") {
            result.force_no_widescreen = true;
            continue;
        }
        if (option == "--vga-aspect") {
            result.force_vga_aspect = true;
            continue;
        }
        if (option == "--assets" ||
            option == "--smoke-frames" ||
            option == "--smoke-level" ||
            option == "--capture-frame") {
            if (index + 1 >= argc) {
                throw std::invalid_argument(
                    option + " requires a value");
            }
            const std::string value = argv[++index];
            if (option == "--assets") {
                result.asset_directory = value;
            } else if (option == "--capture-frame") {
                result.capture_frame = value;
            } else if (option == "--smoke-frames") {
                result.smoke_frames =
                    parse_unsigned(value, "--smoke-frames");
                if (result.smoke_frames == 0) {
                    throw std::out_of_range(
                        "--smoke-frames must be positive");
                }
            } else {
                const std::uint64_t parsed =
                    parse_unsigned(value, "--smoke-level");
                if (parsed < 1 ||
                    parsed > skyroads::kPlayableLevelCount) {
                    throw std::out_of_range(
                        "--smoke-level must be between 1 and 30");
                }
                result.smoke_level =
                    static_cast<std::size_t>(parsed - 1u);
            }
            continue;
        }
        throw std::invalid_argument(
            "unknown option: " + option);
    }
    if (result.smoke_frames != 0) {
        result.hidden = true;
    } else if (result.smoke_level != 0) {
        throw std::invalid_argument(
            "--smoke-level requires --smoke-frames");
    }
    if (result.force_enhanced && result.force_faithful) {
        throw std::invalid_argument(
            "--enhanced and --faithful are mutually exclusive");
    }
    return result;
}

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

constexpr skyroads::ProductRuntimePlatform
compiled_product_runtime_platform() {
#if defined(SKYROADS_PRODUCT_DEFAULT_ENHANCED)
    return skyroads::ProductRuntimePlatform::Android;
#else
    return skyroads::ProductRuntimePlatform::Desktop;
#endif
}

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
    static ProductContent load(skyroads::ProductAssetReader& assets) {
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
            skyroads::decode_picture_archive_sequence(
                assets.read_required("GOMENU.LZS")),
        };
        skyroads::SfxArchive sfx =
            skyroads::decode_sfx_archive(
                assets.read_required("SFX.SND"));
        skyroads::MusicArchive music =
            skyroads::MusicArchive::parse(
                assets.read_required("MUZAX.LZS"));

        skyroads::IntroAnimation animation =
            skyroads::decode_intro_animation(
                assets.read_required("ANIM.LZS"));
        std::vector<uint8_t> intro_sample =
            assets.read_required("INTRO.SND");
        std::vector<uint8_t> demo_bytes =
            assets.read_required("DEMO.REC");
        if (intro_sample.size() != 32'100u ||
            demo_bytes.empty()) {
            throw std::runtime_error(
                "startup sample/recording shape differs");
        }
        skyroads::DemoController demo(
            skyroads::DemoRecording::parse(
                std::move(demo_bytes)));
        return ProductContent(
            std::move(gameplay), std::move(ui),
            std::move(sfx), std::move(music),
            std::move(animation), std::move(intro_sample),
            std::move(demo));
    }

    const skyroads::ProductResources& gameplay() const {
        return gameplay_;
    }
    const ProductUiAssets& ui() const { return ui_; }
    const skyroads::SfxArchive& sfx() const { return sfx_; }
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
    // `installation` holds per-installation progress (SKYROADS.CFG);
    // `shared` holds presentation/audio settings common to all editions.
    ProductPersistence(std::filesystem::path installation,
                       std::filesystem::path shared)
        : directory_(std::move(installation)),
          shared_(std::move(shared)) {}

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

    skyroads::ProductRuntimeSettings
    load_runtime_settings(
        skyroads::ProductRuntimePlatform platform) const {
        const std::vector<uint8_t> bytes =
            read_optional_file(runtime_path());
        const skyroads::ProductRuntimeSettingsLoad load =
            bytes.empty()
            ? skyroads::load_product_runtime_settings(nullptr, 0)
            : skyroads::load_product_runtime_settings(bytes);
        return skyroads::product_runtime_settings_or_default(
            load, platform);
    }

    void save_config(
        const skyroads::ProductConfig& config) const {
        if (directory_.empty()) return;
        write_user_file(
            config_path(),
            skyroads::encode_product_config(config));
    }

    void save_runtime_settings(
        const skyroads::ProductRuntimeSettings& settings) const {
        write_user_file(
            runtime_path(),
            skyroads::encode_product_runtime_settings(settings));
    }

    const std::filesystem::path& directory() const {
        return directory_;
    }

private:
    std::filesystem::path config_path() const {
        return directory_ / "SKYROADS.CFG";
    }
    std::filesystem::path runtime_path() const {
        return shared_ / "SKYROADS.PORT.CFG";
    }

    std::filesystem::path directory_;
    std::filesystem::path shared_;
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

class SdlAudioOutput {
public:
    SdlAudioOutput(
        const skyroads::SfxArchive& sfx,
        const skyroads::MusicArchive& music,
        const std::vector<uint8_t>& intro_sample,
        bool enabled)
        : mixer_(sfx, music),
          sfx_timeline_(sfx),
          intro_player_(intro_sample),
          enabled_(enabled) {
        if (!enabled_) return;
        trace("audio-open-begin");
        const SDL_AudioSpec spec{
            SDL_AUDIO_S16,
            static_cast<int>(
                skyroads::kProductAudioChannelCount),
            static_cast<int>(
                skyroads::kProductAudioSampleRateHz),
        };
        stream_ = SDL_OpenAudioDeviceStream(
            SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
            &spec, nullptr, nullptr);
        if (stream_ == nullptr) {
            fail_sdl("SDL_OpenAudioDeviceStream");
        }
        trace("audio-opened");
    }

    ~SdlAudioOutput() {
        if (stream_ != nullptr) {
            // Setting a null callback takes the stream lock and waits for an
            // in-progress callback.  No callback can touch this object after
            // this synchronization point.
            (void)SDL_SetAudioStreamGetCallback(
                stream_, nullptr, nullptr);
            (void)SDL_PauseAudioStreamDevice(stream_);
            SDL_DestroyAudioStream(stream_);
        }
    }

    SdlAudioOutput(const SdlAudioOutput&) = delete;
    SdlAudioOutput& operator=(const SdlAudioOutput&) = delete;

    void start() {
        if (!enabled_) return;
        if (!SDL_SetAudioStreamGetCallback(
                stream_, &SdlAudioOutput::audio_requested, this)) {
            fail_sdl("SDL_SetAudioStreamGetCallback");
        }
        if (!SDL_ResumeAudioStreamDevice(stream_)) {
            (void)SDL_SetAudioStreamGetCallback(
                stream_, nullptr, nullptr);
            fail_sdl("SDL_ResumeAudioStreamDevice");
        }
        trace("audio-resumed");
    }

    void set_muted(bool muted) {
        muted_.store(muted, std::memory_order_release);
    }

    bool muted() const {
        return muted_.load(std::memory_order_acquire);
    }

    void play_intro_sample() {
        intro_desired_.store(true, std::memory_order_release);
        intro_command_.fetch_add(1, std::memory_order_release);
    }

    void stop_intro_sample() {
        intro_desired_.store(false, std::memory_order_release);
        intro_command_.fetch_add(1, std::memory_order_release);
    }

    skyroads::ProductMusicSubmitResult start_song(
        std::size_t song) {
        if (!enabled_) {
            return skyroads::ProductMusicSubmitResult::Accepted;
        }
        // The original play_song() stops the OPL output before loading a
        // different score.  SDL may already hold rendered frames from the
        // previous score in its stream, so merely queueing the new sequencer
        // command can leave intro music audible after the main menu opens.
        // Serialize against the callback, submit the new command, then drop
        // only the stale queued PCM.  Repeated play_song(n) calls retain the
        // original no-restart behaviour.
        if (requested_song_ == static_cast<int>(song)) {
            trace_song("duplicate", song);
            return skyroads::ProductMusicSubmitResult::Accepted;
        }
        if (!SDL_LockAudioStream(stream_)) {
            fail_sdl("SDL_LockAudioStream");
        }
        const auto result = mixer_.start_song(song);
        if (result == skyroads::ProductMusicSubmitResult::Accepted) {
            if (!SDL_ClearAudioStream(stream_)) {
                (void)SDL_UnlockAudioStream(stream_);
                fail_sdl("SDL_ClearAudioStream");
            }
            requested_song_ = static_cast<int>(song);
            trace_song("queued", song);
        }
        if (!SDL_UnlockAudioStream(stream_)) {
            fail_sdl("SDL_UnlockAudioStream");
        }
        return result;
    }

    skyroads::ProductAudioSubmitResult submit_sfx(
        const skyroads::GameplayAudioCommandTape& tape,
        const skyroads::ProductSfxPlaybackOptions& options) {
        if (!enabled_) {
            return skyroads::ProductAudioSubmitResult::Accepted;
        }
        return sfx_timeline_.submit(tape, options);
    }

    void begin_sfx_timeline() {
        if (enabled_) sfx_timeline_.begin_level();
    }

    void advance_sfx_timeline(std::uint32_t logical_ticks) {
        if (enabled_) sfx_timeline_.advance_by(logical_ticks);
    }

    bool enabled() const { return enabled_; }

    std::uint64_t render_batches() const {
        return render_batches_.load(std::memory_order_acquire);
    }

    bool callback_failed() const {
        return callback_failed_.load(std::memory_order_acquire);
    }

    void set_suspended(bool suspended) {
        const bool previous =
            suspended_.exchange(
                suspended, std::memory_order_acq_rel);
        if (previous == suspended) return;
        suspension_transitions_.fetch_add(
            1, std::memory_order_release);
        if (!enabled_) return;
        const bool succeeded =
            suspended
            ? SDL_PauseAudioStreamDevice(stream_)
            : SDL_ResumeAudioStreamDevice(stream_);
        if (!succeeded) {
            fail_sdl(
                suspended
                ? "SDL_PauseAudioStreamDevice"
                : "SDL_ResumeAudioStreamDevice");
        }
    }

    bool suspended() const {
        return suspended_.load(std::memory_order_acquire);
    }

    std::uint64_t suspension_transitions() const {
        return suspension_transitions_.load(
            std::memory_order_acquire);
    }

    std::uint64_t intro_frames_rendered() const {
        return intro_frames_rendered_.load(
            std::memory_order_acquire);
    }

private:
    static void SDLCALL audio_requested(
        void* userdata,
        SDL_AudioStream* stream,
        int additional_amount,
        int total_amount) {
        (void)total_amount;
        static_cast<SdlAudioOutput*>(userdata)->render_requested(
            stream, additional_amount);
    }

    void render_requested(
        SDL_AudioStream* stream,
        int additional_amount) {
        if (additional_amount <= 0) return;
        constexpr std::size_t kFrames =
            skyroads::kProductMixScratchFrames;
        std::array<skyroads::ProductAudioFrame, kFrames> samples{};
        std::array<skyroads::ProductAudioFrame, kFrames> sfx{};
        std::size_t frames_remaining =
            (static_cast<std::size_t>(additional_amount) +
             sizeof(skyroads::ProductAudioFrame) - 1u) /
            sizeof(skyroads::ProductAudioFrame);
        while (frames_remaining != 0) {
            const std::size_t requested_frames =
                std::min<std::size_t>(
                    kFrames, frames_remaining);
            mixer_.render(samples.data(), requested_frames);
            (void)sfx_timeline_.drain(sfx.data(), requested_frames);
            for (std::size_t index = 0;
                 index != requested_frames; ++index) {
                samples[index].left =
                    skyroads::product_saturating_add_s16(
                        samples[index].left, sfx[index].left);
                samples[index].right =
                    skyroads::product_saturating_add_s16(
                        samples[index].right, sfx[index].right);
            }
            mix_intro_sample(samples.data(), requested_frames);
            if (muted_.load(std::memory_order_acquire)) {
                for (std::size_t index = 0;
                     index < requested_frames; ++index) {
                    samples[index] = {};
                }
            }
            const std::size_t produced_bytes =
                requested_frames *
                sizeof(skyroads::ProductAudioFrame);
            if (!SDL_PutAudioStreamData(
                    stream, samples.data(),
                    static_cast<int>(produced_bytes))) {
                callback_failed_.store(
                    true, std::memory_order_release);
                return;
            }
            frames_remaining -= requested_frames;
            render_batches_.fetch_add(
                1, std::memory_order_release);
        }
    }

    void mix_intro_sample(
        skyroads::ProductAudioFrame* output,
        std::size_t frame_count) {
        const std::uint64_t command =
            intro_command_.load(std::memory_order_acquire);
        if (command != intro_seen_command_) {
            intro_seen_command_ = command;
            if (intro_desired_.load(
                    std::memory_order_acquire)) {
                intro_player_.restart();
            } else {
                intro_player_.stop();
            }
        }
        const std::size_t mixed =
            intro_player_.mix(output, frame_count);
        intro_frames_rendered_.fetch_add(
            mixed, std::memory_order_release);
    }

    skyroads::ProductAudibleMixer mixer_;
    skyroads::ProductSfxTimeline sfx_timeline_;
    skyroads::ProductIntroPcmPlayer intro_player_;
    bool enabled_ = false;
    SDL_AudioStream* stream_ = nullptr;
    std::atomic<bool> muted_{false};
    std::atomic<bool> callback_failed_{false};
    std::atomic<std::uint64_t> render_batches_{0};
    std::atomic<bool> intro_desired_{false};
    std::atomic<std::uint64_t> intro_command_{0};
    std::atomic<std::uint64_t> intro_frames_rendered_{0};
    std::atomic<bool> suspended_{false};
    std::atomic<std::uint64_t> suspension_transitions_{0};
    std::uint64_t intro_seen_command_ = 0;
    // Accessed only by the application's control thread.  The callback owns
    // mixer_ consumption and is excluded during a score transition above.
    int requested_song_ = -1;
};

// Settings added by SkyRoads Definitive (stored in settings.json beside
// the Forged runtime-settings record, which keeps its binary format).
struct ExtendedSettings {
    int crt = 0;  // 0 off, 1 light, 2 strong
    skyroads::WideBackground wide_background = skyroads::WideBackground::Mirror;
};

inline float crt_strength(int level) {
    return level <= 0 ? 0.0f : level == 1 ? 0.45f : 0.8f;
}

std::vector<skyroads::SettingItem> make_setting_items(
    const skyroads::ProductRuntimeSettings& s,
    const ExtendedSettings& e,
    double display_hz) {
    using skyroads::SettingItem;
    std::vector<SettingItem> items;
    auto add = [&](const char* key, const char* section, const char* label,
                   const char* help, std::vector<std::string> choices, int value) {
        SettingItem item;
        item.key = key;
        item.section = section;
        item.label = label;
        item.help = help;
        item.choices = std::move(choices);
        item.value = value;
        items.push_back(std::move(item));
    };
    add("mode", "PRESENTATION", "Display mode",
        "Original 320x200 picture, or 3D at any size.",
        {"Faithful 320x200", "Enhanced 3D"},
        s.presentation == skyroads::ProductPresentationMode::EnhancedGeometry ? 1 : 0);
    add("aspect", "PRESENTATION", "Pixel shape", "4:3 matches the monitors the game was made for.",
        {"VGA 4:3", "Square pixels"},
        s.pixel_aspect == skyroads::ProductPixelAspect::Square ? 1 : 0);
    add("widescreen", "PRESENTATION", "Widescreen", "Fills wide screens in the 3D view.",
        {"Off", "On"}, s.widescreen ? 1 : 0);
    add("wide_background", "PRESENTATION", "Wide background",
        "How the picture behind the road fills a widescreen.",
        {"Mirrored sides", "Zoom to fill", "Stretch", "Black bars"},
        static_cast<int>(e.wide_background));
    add("interpolation", "PRESENTATION", "Smooth motion",
        "Smoother movement on high refresh rate displays.",
        {"Off", "On"}, s.interpolation ? 1 : 0);
    int cap = 0;
    for (std::size_t i = 0; i < std::size(skyroads::kProductFrameLimitOrder); ++i) {
        if (skyroads::kProductFrameLimitOrder[i] == s.frame_limit) cap = int(i);
    }
    add("frame_cap", "PRESENTATION", "Frame rate limit", "How often the picture is redrawn.",
        {"Display (" + std::to_string(std::max(1, int(std::lround(display_hz)))) + " Hz)",
         "60 Hz", "120 Hz", "144 Hz", "165 Hz", "240 Hz", "Unlimited"}, cap);
    add("crt", "PRESENTATION", "CRT effect", "Scanlines like an old monitor.",
        {"Off", "Light", "Strong"}, std::clamp(e.crt, 0, 2));
    add("perf", "PRESENTATION", "Show frame rate", "Displays frames per second.",
        {"Off", "On"}, s.performance_overlay ? 1 : 0);
    add("stereo", "AUDIO", "Sound effects", "Stereo follows the ship across the road.",
        {"Centered", "Stereo"}, s.stereo ? 1 : 0);
    add("mute", "AUDIO", "Mute", "Turns off music and sound effects.", {"Off", "On"}, s.muted ? 1 : 0);
    return items;
}

void apply_setting_item(const skyroads::SettingItem& item,
                        skyroads::ProductRuntimeSettings& s,
                        ExtendedSettings& e) {
    const int v = item.value;
    if (item.key == "mode") {
        s.presentation = v ? skyroads::ProductPresentationMode::EnhancedGeometry
                           : skyroads::ProductPresentationMode::FaithfulIndexed;
    } else if (item.key == "aspect") {
        s.pixel_aspect = v ? skyroads::ProductPixelAspect::Square
                           : skyroads::ProductPixelAspect::VgaCorrected4x3;
    } else if (item.key == "widescreen") {
        s.widescreen = v != 0;
    } else if (item.key == "interpolation") {
        s.interpolation = v != 0;
    } else if (item.key == "frame_cap") {
        s.frame_limit = skyroads::kProductFrameLimitOrder[std::size_t(v)];
    } else if (item.key == "crt") {
        e.crt = v;
    } else if (item.key == "wide_background") {
        e.wide_background = static_cast<skyroads::WideBackground>(std::clamp(v, 0, 3));
    } else if (item.key == "perf") {
        s.performance_overlay = v != 0;
    } else if (item.key == "stereo") {
        s.stereo = v != 0;
    } else if (item.key == "mute") {
        s.muted = v != 0;
    }
}

ExtendedSettings load_extended_settings(const std::filesystem::path& file) {
    ExtendedSettings e;
    std::ifstream in(file, std::ios::binary);
    if (!in) return e;
    std::stringstream text;
    text << in.rdbuf();
    try {
        const skyroads::Json j = skyroads::Json::parse(text.str());
        e.crt = int(std::clamp<std::int64_t>(j["crt"].as_int(0), 0, 2));
        const std::string wide = j["wide_background"].as_string("mirror");
        e.wide_background = wide == "fill" ? skyroads::WideBackground::Fill
            : wide == "stretch" ? skyroads::WideBackground::Stretch
            : wide == "black" ? skyroads::WideBackground::Black
            : skyroads::WideBackground::Mirror;
    } catch (const std::exception&) {
    }
    return e;
}

void save_extended_settings(const std::filesystem::path& file, const ExtendedSettings& e) {
    skyroads::Json j = skyroads::Json::object();
    j["format"] = "skyroads-definitive-settings/1";
    j["crt"] = e.crt;
    static const char* const kWide[] = {"mirror", "fill", "stretch", "black"};
    j["wide_background"] = kWide[static_cast<int>(e.wide_background)];
    std::ofstream(file, std::ios::binary | std::ios::trunc) << j.dump() << '\n';
}

struct UiEvent {
    enum class Kind { Key, Click, Release, Motion, Wheel, Text, DropFile } kind;
    int code = 0;      // scancode or mouse button
    float x = 0;       // pointer position (window points) or wheel delta
    float y = 0;
    std::string text;  // text input, dropped path, or "repeat"
    int clicks = 1;    // mouse button events: 2 = double click
};

class ProductPlatform {
public:
    ProductPlatform(
        bool hidden, bool smoke,
        bool force_enhanced,
        bool force_faithful,
        bool force_no_interpolation,
        bool force_no_performance_overlay,
        bool original_resolution,
        bool force_no_widescreen,
        bool force_vga_aspect,
        std::string capture_frame,
        skyroads::ProductRuntimeSettings& settings,
        std::function<void()> settings_changed,
        std::function<void(bool)> suspension_changed)
        : smoke_(smoke),
          capture_frame_(std::move(capture_frame)),
          settings_(&settings),
          settings_changed_(std::move(settings_changed)),
          suspension_changed_(std::move(suspension_changed)) {
        if (force_enhanced) {
            settings_->presentation =
                skyroads::ProductPresentationMode::EnhancedGeometry;
        }
        if (force_faithful) {
            settings_->presentation =
                skyroads::ProductPresentationMode::FaithfulIndexed;
        }
        if (force_no_interpolation) {
            settings_->interpolation = false;
        }
        if (force_no_performance_overlay) {
            settings_->performance_overlay = false;
        }
        if (original_resolution) {
            settings_->pixel_aspect =
                skyroads::ProductPixelAspect::Square;
            settings_->widescreen = false;
        }
        if (force_no_widescreen) {
            settings_->widescreen = false;
        }
        if (force_vga_aspect) {
            settings_->pixel_aspect =
                skyroads::ProductPixelAspect::VgaCorrected4x3;
        }
        SDL_Log(
            "SkyRoads Definitive presentation=%s widescreen=%d interpolation=%d",
            settings_->presentation ==
                    skyroads::ProductPresentationMode::EnhancedGeometry
                ? "enhanced"
                : "faithful",
            settings_->widescreen ? 1 : 0,
            settings_->interpolation ? 1 : 0);
        if (!SDL_GL_SetAttribute(
                SDL_GL_CONTEXT_PROFILE_MASK,
                SDL_GL_CONTEXT_PROFILE_ES) ||
            !SDL_GL_SetAttribute(
                SDL_GL_CONTEXT_MAJOR_VERSION, 3) ||
            !SDL_GL_SetAttribute(
                SDL_GL_CONTEXT_MINOR_VERSION, 0) ||
            !SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1) ||
            !SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16)) {
            fail_sdl("SDL_GL_SetAttribute");
        }
        const SDL_WindowFlags flags =
            SDL_WINDOW_OPENGL |
            SDL_WINDOW_RESIZABLE |
            (hidden ? SDL_WINDOW_HIDDEN : 0);
        window_ = SDL_CreateWindow(
            "SkyRoads Definitive",
            original_resolution ? 320 : 1280,
            original_resolution ? 200 : 800,
            flags);
        if (window_ == nullptr) {
            fail_sdl("SDL_CreateWindow");
        }
        create_context(false);
        display_refresh_hz_ = detect_display_refresh_hz();
        if (!SDL_AddEventWatch(
                &ProductPlatform::lifecycle_watch, this)) {
            fail_sdl("SDL_AddEventWatch");
        }
        watch_installed_ = true;
        int gamepad_count = 0;
        SDL_JoystickID* gamepad_ids =
            SDL_GetGamepads(&gamepad_count);
        if (gamepad_ids != nullptr) {
            for (int index = 0; index < gamepad_count; ++index) {
                open_gamepad(gamepad_ids[index]);
            }
            SDL_free(gamepad_ids);
        } else {
            // A controller is optional. Hotplug events can still add one
            // later if initial enumeration is unavailable.
            SDL_ClearError();
        }
        next_tick_ns_ = SDL_GetTicksNS();
        next_render_ns_ = next_tick_ns_;
    }

    ~ProductPlatform() {
        trace("platform-destroy-begin");
        if (watch_installed_) {
            SDL_RemoveEventWatch(
                &ProductPlatform::lifecycle_watch, this);
        }
        for (const OpenGamepad& gamepad : gamepads_) {
            SDL_CloseGamepad(gamepad.handle);
        }
        gamepads_.clear();
        destroy_context();
        trace("platform-context-destroyed");
        if (window_ != nullptr) {
            SDL_DestroyWindow(window_);
        }
        trace("platform-window-destroyed");
    }

    ProductPlatform(const ProductPlatform&) = delete;
    ProductPlatform& operator=(const ProductPlatform&) = delete;

    skyroads::ProductSemanticInput& input() {
        return input_;
    }


    bool quitting() const { return quitting_; }

    bool smoke() const { return smoke_; }

    bool enhanced_presentation() const {
        return settings_->presentation ==
            skyroads::ProductPresentationMode::EnhancedGeometry;
    }

    std::uint64_t enhanced_gameplay_presentations() const {
        return enhanced_gameplay_presentations_;
    }

    std::uint64_t context_generation() const {
        return renderer_.context_generation();
    }

    bool consume_intro_fade_interruption() {
        const bool result = intro_fade_interrupted_;
        intro_fade_interrupted_ = false;
        return result;
    }

    std::size_t mesh_upload_count() const {
        return renderer_.mesh_upload_count();
    }

    void set_gameplay_active(bool active) {
        if (active && !gameplay_active_) {
            reset_performance_metrics();
            display_refresh_hz_ = detect_display_refresh_hz();
            next_render_ns_ = SDL_GetTicksNS();
        }
        gameplay_active_ = active;
        if (!active) {
            release_all_touches();
            has_last_gameplay_ = false;
            last_mesh_.reset();
        }
    }

    void pump_events() {
        release_due_touch_actions();
        apply_lifecycle_requests();
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_TERMINATING:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                release_all_touches();
                quitting_ = true;
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                input_.release_source(
                    ProductInputSource::Keyboard);
                input_.release_source(
                    ProductInputSource::Gamepad);
                release_all_touches();
                break;
            case SDL_EVENT_DROP_FILE:
                if (event.drop.data != nullptr) {
                    push_ui_event(
                        {UiEvent::Kind::DropFile, 0, 0, 0,
                         event.drop.data, 0});
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                push_ui_event(
                    {UiEvent::Kind::Click, int(event.button.button),
                     event.button.x, event.button.y, {},
                     int(event.button.clicks)});
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                push_ui_event(
                    {UiEvent::Kind::Release, int(event.button.button),
                     event.button.x, event.button.y, {},
                     int(event.button.clicks)});
                break;
            case SDL_EVENT_MOUSE_MOTION:
                push_ui_event(
                    {UiEvent::Kind::Motion,
                     (event.motion.state & SDL_BUTTON_LMASK) ? 1
                     : (event.motion.state & SDL_BUTTON_RMASK) ? 3
                     : (event.motion.state & SDL_BUTTON_MMASK) ? 2 : 0,
                     event.motion.x, event.motion.y, {}, 0});
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                push_ui_event(
                    {UiEvent::Kind::Wheel, 0,
                     event.wheel.x, event.wheel.y, {}, 0});
                break;
            case SDL_EVENT_TEXT_INPUT:
                if (event.text.text != nullptr) {
                    push_ui_event(
                        {UiEvent::Kind::Text, 0, 0, 0, event.text.text, 0});
                }
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
                if (event.type == SDL_EVENT_KEY_DOWN) {
                    push_ui_event(
                        {UiEvent::Kind::Key,
                         int(event.key.scancode), 0, 0,
                         event.key.repeat ? "repeat" : "", 0});
                }
                {
                    handle_key(
                        event.key.scancode,
                        event.type == SDL_EVENT_KEY_DOWN,
                        event.key.repeat);
                }
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP:
                handle_gamepad_button(
                    event.gbutton.button,
                    event.type ==
                        SDL_EVENT_GAMEPAD_BUTTON_DOWN);
                break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                handle_gamepad_axis(
                    event.gaxis.axis, event.gaxis.value);
                break;
            case SDL_EVENT_GAMEPAD_ADDED:
                open_gamepad(event.gdevice.which);
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                close_gamepad(event.gdevice.which);
                break;
            case SDL_EVENT_FINGER_DOWN:
                handle_touch_down(
                    event.tfinger.fingerID,
                    event.tfinger.x,
                    event.tfinger.y);
                break;
            case SDL_EVENT_FINGER_MOTION:
                handle_touch_move(
                    event.tfinger.fingerID,
                    event.tfinger.x,
                    event.tfinger.y);
                break;
            case SDL_EVENT_FINGER_UP:
                handle_touch_up(
                    event.tfinger.fingerID,
                    event.tfinger.x,
                    event.tfinger.y);
                break;
            case SDL_EVENT_FINGER_CANCELED:
                handle_touch_cancel(event.tfinger.fingerID);
                break;
            default:
                break;
            }
        }
        apply_lifecycle_requests();
        release_due_touch_actions();
    }

    // Generic UI event queue for the library browser and editor. Gameplay
    // input continues to flow through the semantic input state.
    std::vector<UiEvent> take_ui_events() {
        std::vector<UiEvent> out;
        out.swap(ui_events_);
        return out;
    }
    void clear_ui_events() { ui_events_.clear(); }
    void set_ui_capture(bool capture) {
        ui_capture_ = capture;
        if (!capture) ui_events_.clear();
    }

    void window_pixel_size(int& width, int& height) const {
        if (!SDL_GetWindowSizeInPixels(window_, &width, &height)) {
            fail_sdl("SDL_GetWindowSizeInPixels");
        }
    }

    float window_pixel_density() const {
        const float d = SDL_GetWindowPixelDensity(window_);
        return d > 0.0f ? d : 1.0f;
    }

    void set_text_input(bool enabled) {
        if (enabled) SDL_StartTextInput(window_);
        else SDL_StopTextInput(window_);
    }

    const ExtendedSettings& extended() const { return extended_; }
    void set_extended(const ExtendedSettings& settings) {
        extended_ = settings;
        apply_extended();
    }
    void apply_extended() {
        renderer_.set_crt_strength(crt_strength(extended_.crt));
        renderer_.set_wide_background(extended_.wide_background);
    }
    void set_extended_changed(std::function<void()> callback) {
        extended_changed_ = std::move(callback);
    }
    // Applies one settings-view item to both settings records and persists.
    void apply_setting(const skyroads::SettingItem& item) {
        apply_setting_item(item, *settings_, extended_);
        apply_extended();
        next_render_ns_ = SDL_GetTicksNS();
    }
    skyroads::ProductRuntimeSettings& runtime_settings() { return *settings_; }
    double display_refresh_hz() const { return display_refresh_hz_; }
    void notify_settings_changed() {
        if (settings_changed_) settings_changed_();
        if (extended_changed_) extended_changed_();
    }

    void set_window_title(const std::string& title) {
        SDL_SetWindowTitle(window_, title.c_str());
    }

    void present_canvas(const std::vector<uint8_t>& rgba,
                        int width, int height) {
        if (suspended_) return;
        make_current();
        int out_w = 0;
        int out_h = 0;
        window_pixel_size(out_w, out_h);
        renderer_.draw_rgba_canvas(
            api_, rgba.data(), width, height, out_w, out_h);
        finish_present();
    }

    // Editor: full-window canvas plus a live enhanced 3D view confined to
    // `px,py,pw,ph` (window pixels, GL origin bottom-left).
    void present_canvas_with_preview(
        const std::vector<uint8_t>& rgba, int width, int height,
        int px, int py, int pw, int ph,
        const std::shared_ptr<const skyroads::ProductSceneMesh>& mesh,
        const skyroads::GameplayScene& previous,
        const skyroads::GameplayScene& current,
        double alpha,
        const skyroads::ProductEnhancedRasterLayers& layers,
        const skyroads::UiCanvas* overlay = nullptr) {
        if (suspended_) return;
        make_current();
        int out_w = 0;
        int out_h = 0;
        window_pixel_size(out_w, out_h);
        renderer_.draw_rgba_canvas(api_, rgba.data(), width, height, out_w, out_h);
        if (pw > 8 && ph > 8) {
            auto packet = skyroads::make_product_presentation_packet(
                mesh, previous, current, alpha,
                {pw, ph, skyroads::ProductPresentationMode::EnhancedGeometry,
                 settings_->pixel_aspect, true});
            for (auto* rect : {&packet.viewport.output, &packet.viewport.content,
                               &packet.viewport.central_logical}) {
                rect->x += px;
                rect->y += py;
            }
            api_.enable(skyroads::gles3::kScissorTest);
            api_.scissor(px, py, pw, ph);
            renderer_.draw_enhanced(api_, packet, layers);
            api_.disable(skyroads::gles3::kScissorTest);
            if (overlay != nullptr && overlay->width() > 0) {
                // Outlines over the 3D picture (transparent elsewhere).
                renderer_.draw_rgba_canvas_region(api_, overlay->pixels().data(), overlay->width(),
                                                  overlay->height(), px, py, pw, ph, true);
            }
        }
        finish_present();
    }

    void present_indexed(
        const skyroads::IndexedFrame& pixels,
        const skyroads::GameplayPalette& palette) {
        if (suspended_) return;
        make_current();
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSizeInPixels(
                window_, &width, &height)) {
            fail_sdl("SDL_GetWindowSizeInPixels");
        }
        const skyroads::ProductViewportLayout viewport =
            skyroads::make_product_viewport_layout({
                width, height,
                skyroads::ProductPresentationMode::FaithfulIndexed,
                settings_->pixel_aspect,
                false,
            });
        renderer_.draw_faithful_indexed(
            api_, pixels, palette, viewport);
        finish_present();
    }

    void fade_indexed(
        const skyroads::ProductUiSurface& surface,
        bool fade_in,
        std::uint16_t logical_ticks = 18) {
        const std::size_t steps = smoke_
            ? 1u
            : std::max<std::size_t>(1u, logical_ticks);
        std::uint64_t next_step_ns = SDL_GetTicksNS();
        for (std::size_t step = 0;
             step <= steps && !quitting_; ++step) {
            // intro.c:fade_palette first quantizes Time to an integer
            // percentage and then performs signed component interpolation.
            // Keep both divisions: component*step/steps is observably
            // different during the first dark VGA frames.
            const int percentage = static_cast<int>(
                step * 100u / steps);
            skyroads::GameplayPalette palette =
                surface.palette;
            for (auto& color : palette) {
                auto interpolate = [fade_in, percentage](
                                       uint8_t component) {
                    const int first =
                        fade_in ? 0 : static_cast<int>(component);
                    const int second =
                        fade_in ? static_cast<int>(component) : 0;
                    return static_cast<uint8_t>(
                        first +
                        (second - first) * percentage / 100);
                };
                color.red = interpolate(color.red);
                color.green = interpolate(color.green);
                color.blue = interpolate(color.blue);
            }
            present_indexed(surface.pixels, palette);
            pump_events();
            if (!smoke_ && step != steps) {
                const std::uint64_t nanoseconds =
                    UINT64_C(1000000000) *
                    logical_ticks /
                    skyroads::kProductLogicalTicksPerSecond /
                    steps;
                next_step_ns += nanoseconds;
                while (!quitting_) {
                    const std::uint64_t now = SDL_GetTicksNS();
                    if (now >= next_step_ns) break;
                    const std::uint64_t remaining =
                        next_step_ns - now;
                    SDL_DelayNS(
                        std::min<std::uint64_t>(
                            remaining,
                            UINT64_C(2000000)));
                }
            }
        }
    }

    bool present_gameplay(
        const skyroads::IndexedFrame& pixels,
        const skyroads::GameplayPalette& palette,
        const std::shared_ptr<const skyroads::ProductSceneMesh>& mesh,
        const skyroads::GameplayScene& previous,
        const skyroads::GameplayScene& current,
        const skyroads::ProductEnhancedRasterLayers& raster_layers,
        double alpha) {
        if (suspended_) return false;
        has_last_gameplay_ = true;
        last_mesh_ = mesh;
        last_previous_ = &previous;
        last_current_ = &current;
        last_layers_ = &raster_layers;
        last_alpha_ = alpha;
        last_indexed_ = pixels;
        last_palette_ = palette;
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSizeInPixels(
                window_, &width, &height)) {
            fail_sdl("SDL_GetWindowSizeInPixels");
        }
        // The enhanced policy has an exact compatibility point.  At the
        // original logical resolution it presents the deterministic indexed
        // raster, not a merely similar hardware-triangle reconstruction.
        if (skyroads::product_uses_faithful_indexed_compatibility({
                width,
                height,
                settings_->presentation,
                settings_->pixel_aspect,
                settings_->widescreen,
            })) {
            if (show_performance_overlay()) {
                skyroads::ProductUiSurface display{pixels, palette};
                draw_performance_overlay(display);
                present_indexed(display.pixels, display.palette);
            } else {
                present_indexed(pixels, palette);
            }
            note_performance_frame();
            return false;
        }
        make_current();
        const double effective_alpha =
            settings_->interpolation ? alpha : 1.0;
        auto packet =
            skyroads::make_product_presentation_packet(
                mesh, previous, current,
                effective_alpha,
                {
                    width, height,
                    skyroads::ProductPresentationMode::EnhancedGeometry,
                    settings_->pixel_aspect,
                    settings_->widescreen,
                });
        // Palette fades are presentation state. Keep the enhanced geometry
        // active while applying the exact palette supplied by the game.
        packet.sample.palette = palette;
        const skyroads::ProductEnhancedRasterLayers* display_layers =
            &raster_layers;
        if (show_performance_overlay()) {
            // The diagnostics variant retains several full indexed frame
            // buffers. It is optional, so never reserve it on SDL's mobile
            // entry-thread stack merely to render the normal path.
            auto decorated_layers =
                std::make_unique<skyroads::ProductEnhancedRasterLayers>(
                    raster_layers);
            skyroads::ProductUiSurface display{
                decorated_layers->foreground,
                packet.sample.palette,
            };
            draw_performance_overlay(display);
            decorated_layers->foreground = display.pixels;
            packet.sample.palette = display.palette;
            for (std::size_t y = 3; y < 27; ++y) {
                for (std::size_t x = 3; x < 82; ++x) {
                    decorated_layers->overlay_mask[
                        y * skyroads::kFaithfulWidth + x] = 1;
                }
            }
            decorated_layers->overlay_visible = true;
            display_layers = decorated_layers.get();
            renderer_.draw_enhanced(api_, packet, *display_layers);
        } else {
            renderer_.draw_enhanced(api_, packet, *display_layers);
        }
        ++enhanced_gameplay_presentations_;
        if (!enhanced_gameplay_diagnostic_reported_) {
            SDL_Log(
                "enhanced gameplay renderer active "
                "size=%dx%d interpolation=%d",
                width, height, settings_->interpolation ? 1 : 0);
            enhanced_gameplay_diagnostic_reported_ = true;
        }
        finish_present();
        note_performance_frame();
        return true;
    }

    void present_enhanced_for_smoke(
        const std::shared_ptr<const skyroads::ProductSceneMesh>& mesh,
        const skyroads::GameplayScene& previous,
        const skyroads::GameplayScene& current,
        const skyroads::ProductEnhancedRasterLayers& raster_layers) {
        if (suspended_) return;
        make_current();
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSizeInPixels(
                window_, &width, &height)) {
            fail_sdl("SDL_GetWindowSizeInPixels");
        }
        const auto packet =
            skyroads::make_product_presentation_packet(
                mesh, previous, current, 0.5,
                {
                    width, height,
                    skyroads::ProductPresentationMode::EnhancedGeometry,
                    settings_->pixel_aspect,
                    true,
                });
        renderer_.draw_enhanced(api_, packet, raster_layers);
        finish_present();
    }

    void wait_until_next_outer_frame(
        const std::function<void(double)>& present) {
        if (smoke_) {
            pump_events();
            present(1.0);
            return;
        }
        note_gameplay_tick();
        constexpr std::uint64_t second =
            UINT64_C(1000000000);
        // One frame is one 36 Hz tick: five PIT periods of 6628/1193182 s,
        // kept as an exact rational number of nanoseconds.
        constexpr std::uint64_t numerator =
            second * skyroads::kPitPeriodsPerTick * skyroads::kPitDivisor;
        constexpr std::uint64_t denominator = skyroads::kPitInputHz;
        constexpr std::uint64_t frame_floor = numerator / denominator;
        constexpr std::uint64_t frame_remainder = numerator % denominator;
        std::uint64_t start = next_tick_ns_;
        next_tick_ns_ += frame_floor;
        tick_remainder_ += frame_remainder;
        if (tick_remainder_ >= denominator) {
            ++next_tick_ns_;
            tick_remainder_ -= denominator;
        }
        while (!quitting_) {
            pump_events();
            if (input_.consume_pressed(
                    ProductAction::Overlay)) {
                run_settings_overlay_from_game();
                start = SDL_GetTicksNS();
                next_tick_ns_ = start + frame_floor;
                tick_remainder_ = 0;
                next_render_ns_ = start;
            }
            const std::uint64_t now = SDL_GetTicksNS();
            if (now >= next_tick_ns_) break;
            if (enhanced_presentation()) {
                const double cap_hz =
                    skyroads::product_frame_limit_hz(
                        settings_->frame_limit,
                        display_refresh_hz_);
                if (cap_hz <= 0.0 || now >= next_render_ns_) {
                    const double alpha =
                        next_tick_ns_ <= start
                        ? 1.0
                        : std::clamp(
                            static_cast<double>(now - start) /
                                static_cast<double>(
                                    next_tick_ns_ - start),
                            0.0, 1.0);
                    present(alpha);
                    if (cap_hz <= 0.0) {
                        next_render_ns_ = SDL_GetTicksNS();
                        continue;
                    }
                    const std::uint64_t interval =
                        std::max<std::uint64_t>(
                            1u,
                            static_cast<std::uint64_t>(
                                std::llround(
                                    static_cast<double>(second) /
                                    cap_hz)));
                    do {
                        next_render_ns_ += interval;
                    } while (next_render_ns_ <= now);
                }
            }
            const std::uint64_t deadline =
                enhanced_presentation()
                ? std::min(next_tick_ns_, next_render_ns_)
                : next_tick_ns_;
            const std::uint64_t after_present = SDL_GetTicksNS();
            if (after_present >= deadline) continue;
            const std::uint64_t remaining = deadline - after_present;
            if (remaining > UINT64_C(2000000)) {
                SDL_DelayNS(
                    std::min<std::uint64_t>(
                        remaining - UINT64_C(1000000),
                        UINT64_C(4000000)));
            }
        }
        const std::uint64_t now = SDL_GetTicksNS();
        if (now > next_tick_ns_ + frame_floor) {
            // A stalled window or debugger must not produce a catch-up burst.
            next_tick_ns_ = now;
            tick_remainder_ = 0;
            next_render_ns_ = now;
        }
        if (enhanced_presentation()) return;
        const double alpha =
            next_tick_ns_ <= start
            ? 1.0
            : std::clamp(
                static_cast<double>(now - start) /
                    static_cast<double>(next_tick_ns_ - start),
                0.0, 1.0);
        present(alpha);
    }

    void set_overlay_base(
        const skyroads::IndexedFrame& pixels,
        const skyroads::GameplayPalette& palette) {
        overlay_base_.pixels = pixels;
        overlay_base_.palette = palette;
        has_overlay_base_ = true;
    }

    void run_settings_overlay(
        const skyroads::ProductUiSurface& base) {
        overlay_base_ = base;
        has_overlay_base_ = true;
        run_settings_overlay_from_game();
    }

    void smoke_recreate_context() {
        if (!smoke_) {
            throw std::logic_error(
                "context recreation seam is smoke-only");
        }
        enter_background();
        enter_foreground();
    }

private:
    ExtendedSettings extended_;
    std::function<void()> extended_changed_;
    // Last gameplay presentation: the in-game settings overlay redraws it
    // underneath its panel. Pointers refer to the gameplay video adapter's
    // members and are only used while gameplay is active.
    bool has_last_gameplay_ = false;
    std::shared_ptr<const skyroads::ProductSceneMesh> last_mesh_;
    const skyroads::GameplayScene* last_previous_ = nullptr;
    const skyroads::GameplayScene* last_current_ = nullptr;
    const skyroads::ProductEnhancedRasterLayers* last_layers_ = nullptr;
    double last_alpha_ = 1.0;
    skyroads::IndexedFrame last_indexed_{};
    skyroads::GameplayPalette last_palette_{};

    void push_ui_event(UiEvent event) {
        if (ui_capture_) ui_events_.push_back(std::move(event));
    }
    std::vector<UiEvent> ui_events_;
    bool ui_capture_ = false;
    struct OpenGamepad {
        SDL_JoystickID id = 0;
        SDL_Gamepad* handle = nullptr;
    };

    void open_gamepad(SDL_JoystickID id) {
        const auto existing = std::find_if(
            gamepads_.begin(), gamepads_.end(),
            [id](const OpenGamepad& gamepad) {
                return gamepad.id == id;
            });
        if (existing != gamepads_.end()) return;
        SDL_Gamepad* handle = SDL_OpenGamepad(id);
        if (handle == nullptr) {
            SDL_ClearError();
            return;
        }
        gamepads_.push_back({id, handle});
    }

    void close_gamepad(SDL_JoystickID id) {
        const auto found = std::find_if(
            gamepads_.begin(), gamepads_.end(),
            [id](const OpenGamepad& gamepad) {
                return gamepad.id == id;
            });
        if (found == gamepads_.end()) return;
        SDL_CloseGamepad(found->handle);
        gamepads_.erase(found);
        input_.release_source(ProductInputSource::Gamepad);
    }

    static bool SDLCALL lifecycle_watch(
        void* userdata, SDL_Event* event) {
        ProductPlatform* self =
            static_cast<ProductPlatform*>(userdata);
        switch (event->type) {
        case SDL_EVENT_TERMINATING:
            self->terminate_requested_.store(
                true, std::memory_order_release);
            break;
        case SDL_EVENT_WILL_ENTER_BACKGROUND:
        case SDL_EVENT_DID_ENTER_BACKGROUND:
            self->background_requested_.store(
                true, std::memory_order_release);
            break;
        case SDL_EVENT_WILL_ENTER_FOREGROUND:
        case SDL_EVENT_DID_ENTER_FOREGROUND:
            self->foreground_requested_.store(
                true, std::memory_order_release);
            break;
        default:
            break;
        }
        return true;
    }

    void apply_lifecycle_requests() {
        if (terminate_requested_.exchange(
                false, std::memory_order_acq_rel)) {
            enter_background();
            quitting_ = true;
        }
        if (background_requested_.exchange(
                false, std::memory_order_acq_rel)) {
            enter_background();
        }
        if (foreground_requested_.exchange(
                false, std::memory_order_acq_rel) &&
            !quitting_) {
            enter_foreground();
        }
    }

    void enter_background() {
        if (suspended_) return;
        release_all_touches();
        suspended_ = true;
        suspension_changed_(true);
    }

    void enter_foreground() {
        if (!suspended_) return;
        recreate_context();
        // Discard elapsed wall time while the app was suspended.  The next
        // simulation deadline starts now; no burst of catch-up ticks can
        // occur after an Android foreground transition.
        next_tick_ns_ = SDL_GetTicksNS();
        next_render_ns_ = next_tick_ns_;
        tick_remainder_ = 0;
        suspended_ = false;
        suspension_changed_(false);
    }

    void create_context(bool lost) {
        context_ = SDL_GL_CreateContext(window_);
        if (context_ == nullptr) {
            fail_sdl("SDL_GL_CreateContext (OpenGL ES 3)");
        }
        make_current();
        if (!SDL_GL_SetSwapInterval(0)) {
            // The product owns both the recovered 30 Hz tick and the
            // independent enhanced presentation cadence.
            SDL_ClearError();
        }
        if (lost) {
            renderer_.abandon_lost_context();
        }
        renderer_.create_context_resources(api_);
        GLint major = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        if (major < 3) {
            throw std::runtime_error(
                "SDL created an OpenGL ES context older than 3.0");
        }
    }

    double detect_display_refresh_hz() const {
        if (window_ == nullptr) return 60.0;
        const SDL_DisplayID display =
            SDL_GetDisplayForWindow(window_);
        if (display == 0) {
            SDL_ClearError();
            return 60.0;
        }
        const SDL_DisplayMode* mode =
            SDL_GetCurrentDisplayMode(display);
        if (mode == nullptr) {
            SDL_ClearError();
            return 60.0;
        }
        if (mode->refresh_rate_numerator > 0 &&
            mode->refresh_rate_denominator > 0) {
            return static_cast<double>(
                       mode->refresh_rate_numerator) /
                static_cast<double>(
                    mode->refresh_rate_denominator);
        }
        return mode->refresh_rate > 1.0f
            ? static_cast<double>(mode->refresh_rate)
            : 60.0;
    }

    bool show_performance_overlay() const {
        return settings_->performance_overlay;
    }

    void draw_performance_overlay(
        skyroads::ProductUiSurface& display) const {
        const skyroads::ProductUiOverlayColors colors =
            skyroads::product_ui_overlay_colors(display);
        skyroads::product_ui_rect(
            display, 3, 3, 79, 24, colors.background);
        const int fps = std::max(
            0, static_cast<int>(std::lround(measured_fps_)));
        const int tps_tenths = std::max(
            0, static_cast<int>(std::lround(measured_tps_ * 10.0)));
        skyroads::product_ui_text(
            display, 8, 7,
            "FPS " + std::to_string(fps), colors.foreground);
        skyroads::product_ui_text(
            display, 8, 17,
            "TPS " + std::to_string(tps_tenths / 10) + "." +
                std::to_string(tps_tenths % 10),
            colors.accent);
    }

    void reset_performance_metrics() {
        performance_window_start_ns_ = SDL_GetTicksNS();
        performance_window_frames_ = 0;
        performance_window_ticks_ = 0;
        measured_fps_ = 0.0;
        measured_tps_ = 0.0;
    }

    void update_performance_metrics(std::uint64_t now) {
        if (performance_window_start_ns_ == 0) {
            performance_window_start_ns_ = now;
            return;
        }
        const std::uint64_t elapsed =
            now - performance_window_start_ns_;
        if (elapsed < UINT64_C(500000000)) return;
        measured_fps_ =
            static_cast<double>(performance_window_frames_) *
            1.0e9 / static_cast<double>(elapsed);
        measured_tps_ =
            static_cast<double>(performance_window_ticks_) *
            1.0e9 / static_cast<double>(elapsed);
        performance_window_start_ns_ = now;
        performance_window_frames_ = 0;
        performance_window_ticks_ = 0;
    }

    void note_performance_frame() {
        ++performance_window_frames_;
        update_performance_metrics(SDL_GetTicksNS());
    }

    void note_gameplay_tick() {
        ++performance_window_ticks_;
        update_performance_metrics(SDL_GetTicksNS());
    }

    void destroy_context() {
        if (context_ == nullptr) return;
        trace("context-destroy-begin");
        if (SDL_GL_MakeCurrent(window_, context_)) {
            glFinish();
            if (renderer_.ready()) {
                renderer_.destroy_context_resources(api_);
                // ANGLE may defer object deletion.  Complete that work while
                // the EGL surface/context are unquestionably live.
                glFinish();
            }
            trace("context-resources-destroyed");
        } else {
            // A genuinely lost platform context cannot accept deletion
            // commands.  The renderer's tested loss seam discards names.
            renderer_.abandon_lost_context();
            SDL_ClearError();
        }
        (void)SDL_GL_MakeCurrent(window_, nullptr);
        trace("context-unbound");
        SDL_GL_DestroyContext(context_);
        trace("context-handle-destroyed");
        context_ = nullptr;
    }

    void recreate_context() {
        if (context_ == nullptr) {
            create_context(false);
            return;
        }

        // Do not tear down ANGLE's last live context between generations.
        // In particular, that can race D3D11 backend work on Windows.  SDL
        // makes a newly-created context current, so create the replacement
        // while the old one is still current and share its object namespace
        // solely for the handoff.
        if (!SDL_GL_MakeCurrent(window_, context_)) {
            // Mobile platforms may invalidate the old handle while
            // backgrounded. There is no object namespace to hand off.
            const SDL_GLContext lost = context_;
            context_ = nullptr;
            renderer_.abandon_lost_context();
            SDL_ClearError();
            (void)SDL_GL_DestroyContext(lost);
            create_context(false);
            return;
        }
        glFinish();
        const SDL_GLContext previous = context_;
        if (!SDL_GL_SetAttribute(
                SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1)) {
            fail_sdl("SDL_GL_SetAttribute (share context)");
        }
        SDL_GLContext replacement =
            SDL_GL_CreateContext(window_);
        (void)SDL_GL_SetAttribute(
            SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
        if (replacement == nullptr) {
            fail_sdl("SDL_GL_CreateContext (replacement)");
        }
        context_ = replacement;
        if (!SDL_GL_SetSwapInterval(0)) {
            SDL_ClearError();
        }

        // The old object names belong to the previous renderer generation.
        // Drop them without issuing deletes through the new context, then
        // retire the old handle while the replacement keeps EGL/ANGLE alive.
        renderer_.abandon_lost_context();
        if (!SDL_GL_DestroyContext(previous)) {
            fail_sdl("SDL_GL_DestroyContext (previous)");
        }
        renderer_.create_context_resources(api_);

        GLint major = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        if (major < 3) {
            throw std::runtime_error(
                "replacement OpenGL ES context is older than 3.0");
        }
    }

    void make_current() {
        if (context_ == nullptr ||
            !SDL_GL_MakeCurrent(window_, context_)) {
            fail_sdl("SDL_GL_MakeCurrent");
        }
    }

    void finish_present() {
        if (panel_ != nullptr && panel_->width() > 0) {
            int width = 0;
            int height = 0;
            window_pixel_size(width, height);
            renderer_.draw_rgba_canvas_region(
                api_, panel_->pixels().data(), panel_->width(), panel_->height(),
                panel_x_, height - panel_y_ - panel_->height());
        }
        const GLenum error = glGetError();
        if (error != GL_NO_ERROR) {
            throw std::runtime_error(
                "OpenGL ES presentation failed with error " +
                std::to_string(static_cast<unsigned>(error)));
        }
        if (!capture_frame_.empty() && !capture_written_ &&
            capture_skip_ > 0) {
            --capture_skip_;
        } else if (!capture_frame_.empty() && !capture_written_) {
            int width = 0;
            int height = 0;
            if (!SDL_GetWindowSizeInPixels(
                    window_, &width, &height)) {
                fail_sdl("SDL_GetWindowSizeInPixels");
            }
            std::vector<uint8_t> rgba(
                static_cast<std::size_t>(width) *
                static_cast<std::size_t>(height) * 4u);
            glReadPixels(
                0, 0, width, height,
                GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
            if (glGetError() != GL_NO_ERROR) {
                throw std::runtime_error(
                    "OpenGL ES frame capture failed");
            }
            std::ofstream output(
                capture_frame_,
                std::ios::binary | std::ios::trunc);
            if (!output) {
                throw std::runtime_error(
                    "cannot create frame capture: " +
                    capture_frame_);
            }
            output << "P6\n" << width << ' ' << height
                   << "\n255\n";
            for (int y = height - 1; y >= 0; --y) {
                const uint8_t* row = rgba.data() +
                    static_cast<std::size_t>(y) *
                    static_cast<std::size_t>(width) * 4u;
                for (int x = 0; x < width; ++x) {
                    output.write(
                        reinterpret_cast<const char*>(
                            row + static_cast<std::size_t>(x) * 4u),
                        3);
                }
            }
            if (!output) {
                throw std::runtime_error(
                    "cannot write complete frame capture");
            }
            capture_written_ = true;
        }
        SDL_GL_SwapWindow(window_);
    }

    static std::optional<ProductAction> keyboard_action(
        SDL_Scancode code) {
        switch (code) {
        case SDL_SCANCODE_UP:
        case SDL_SCANCODE_W:
            return ProductAction::Up;
        case SDL_SCANCODE_DOWN:
        case SDL_SCANCODE_S:
            return ProductAction::Down;
        case SDL_SCANCODE_LEFT:
        case SDL_SCANCODE_A:
            return ProductAction::Left;
        case SDL_SCANCODE_RIGHT:
        case SDL_SCANCODE_D:
            return ProductAction::Right;
        case SDL_SCANCODE_SPACE:
            return ProductAction::Jump;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
            return ProductAction::Confirm;
        case SDL_SCANCODE_ESCAPE:
            return ProductAction::Back;
        case SDL_SCANCODE_F1:
        case SDL_SCANCODE_TAB:
        case SDL_SCANCODE_P:
            return ProductAction::Overlay;
        default:
            return std::nullopt;
        }
    }

    void handle_key(
        SDL_Scancode code, bool down, bool repeat) {
        const auto action = keyboard_action(code);
        if (!action || (repeat && down)) return;
        input_.set(
            ProductInputSource::Keyboard,
            *action, down);
    }

    void handle_gamepad_button(uint8_t button, bool down) {
        std::optional<ProductAction> action;
        switch (button) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP:
            action = ProductAction::Up;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
            action = ProductAction::Down;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
            action = ProductAction::Left;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
            action = ProductAction::Right;
            break;
        case SDL_GAMEPAD_BUTTON_SOUTH:
            action = gameplay_active_
                ? ProductAction::Jump
                : ProductAction::Confirm;
            break;
        case SDL_GAMEPAD_BUTTON_EAST:
            action = ProductAction::Back;
            break;
        case SDL_GAMEPAD_BUTTON_START:
            action = ProductAction::Overlay;
            break;
        case SDL_GAMEPAD_BUTTON_NORTH:
            action = ProductAction::Menu;
            break;
        default:
            break;
        }
        if (action) {
            input_.set(
                ProductInputSource::Gamepad,
                *action, down);
        }
    }

    void handle_gamepad_axis(uint8_t axis, Sint16 value) {
        constexpr Sint16 threshold = 12000;
        if (axis == SDL_GAMEPAD_AXIS_LEFTX) {
            input_.set(
                ProductInputSource::Gamepad,
                ProductAction::Left,
                value < -threshold);
            input_.set(
                ProductInputSource::Gamepad,
                ProductAction::Right,
                value > threshold);
        } else if (axis == SDL_GAMEPAD_AXIS_LEFTY) {
            input_.set(
                ProductInputSource::Gamepad,
                ProductAction::Up,
                value < -threshold);
            input_.set(
                ProductInputSource::Gamepad,
                ProductAction::Down,
                value > threshold);
        }
    }

    void handle_touch_down(
        SDL_FingerID finger, float x, float y) {
        update_android_touch_overlay_bounds();
        apply_touch_changes(android_touch_.down(
            static_cast<int64_t>(finger), x, y,
            SDL_GetTicksNS() / UINT64_C(1000000), gameplay_active_));
    }

    void handle_touch_move(
        SDL_FingerID finger, float x, float y) {
        apply_touch_changes(android_touch_.move(
            static_cast<int64_t>(finger), x, y,
            SDL_GetTicksNS() / UINT64_C(1000000)));
    }

    void update_android_touch_overlay_bounds() {
#if defined(SKYROADS_PRODUCT_DEFAULT_ENHANCED)
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSizeInPixels(window_, &width, &height) ||
            width <= 0 || height <= 0) return;
        const skyroads::ProductViewportLayout viewport =
            skyroads::make_product_viewport_layout({
                width, height,
                skyroads::ProductPresentationMode::EnhancedGeometry,
                settings_->pixel_aspect,
                settings_->widescreen,
            });
        constexpr float left = 288.0f;
        constexpr float top = 4.0f;
        constexpr float size = 28.0f;
        const auto& central = viewport.central_logical;
        android_touch_.set_overlay_bounds(
            (static_cast<float>(central.x) +
             left * static_cast<float>(central.width) / 320.0f) /
                static_cast<float>(viewport.output.width),
            (static_cast<float>(central.x) +
             (left + size) * static_cast<float>(central.width) / 320.0f) /
                static_cast<float>(viewport.output.width),
            (static_cast<float>(central.y) +
             (top + size) * static_cast<float>(central.height) / 200.0f) /
                static_cast<float>(viewport.output.height));
#endif
    }

    void handle_touch_up(SDL_FingerID finger, float x, float y) {
        apply_touch_changes(android_touch_.up(
            static_cast<int64_t>(finger), x, y,
            SDL_GetTicksNS() / UINT64_C(1000000)));
    }

    void handle_touch_cancel(SDL_FingerID finger) {
        apply_touch_changes(android_touch_.cancel(
            static_cast<int64_t>(finger)));
    }

    void apply_touch_changes(
        const std::vector<skyroads::AndroidTouchActionChange>& changes) {
        for (const auto& change : changes) {
            const std::size_t index = static_cast<std::size_t>(change.action);
            if (change.down) {
                ++touch_counts_[index];
                touch_release_deadline_ns_[index] = 0;
            } else if (touch_counts_[index] != 0) {
                if (change.action == ProductAction::Jump) {
                    touch_release_deadline_ns_[index] = SDL_GetTicksNS() +
                        UINT64_C(120000000);
                    continue;
                }
                --touch_counts_[index];
            }
            input_.set(
                ProductInputSource::Touch,
                change.action, touch_counts_[index] != 0);
        }
    }

    void release_all_touches() {
        apply_touch_changes(android_touch_.cancel_all());
        input_.release_source(ProductInputSource::Touch);
        touch_counts_.fill(0);
        touch_release_deadline_ns_.fill(0);
    }

    void release_due_touch_actions() {
        const std::uint64_t now = SDL_GetTicksNS();
        for (std::size_t index = 0;
             index < touch_release_deadline_ns_.size(); ++index) {
            if (touch_release_deadline_ns_[index] == 0 ||
                now < touch_release_deadline_ns_[index]) continue;
            touch_release_deadline_ns_[index] = 0;
            touch_counts_[index] = 0;
            input_.set(ProductInputSource::Touch,
                static_cast<ProductAction>(index), false);
        }
    }

    // Redraws what is behind the settings panel in the current mode.
    void draw_overlay_background(int width, int height) {
        const bool enhanced = gameplay_active_ && has_last_gameplay_ && last_mesh_ &&
            !skyroads::product_uses_faithful_indexed_compatibility({
                width, height, settings_->presentation,
                settings_->pixel_aspect, settings_->widescreen});
        if (enhanced) {
            auto packet = skyroads::make_product_presentation_packet(
                last_mesh_, *last_previous_, *last_current_,
                settings_->interpolation ? last_alpha_ : 1.0,
                {width, height, skyroads::ProductPresentationMode::EnhancedGeometry,
                 settings_->pixel_aspect, settings_->widescreen});
            packet.sample.palette = last_palette_;
            renderer_.draw_enhanced(api_, packet, *last_layers_);
            return;
        }
        const skyroads::ProductViewportLayout viewport =
            skyroads::make_product_viewport_layout({
                width, height,
                skyroads::ProductPresentationMode::FaithfulIndexed,
                settings_->pixel_aspect, false});
        if (gameplay_active_ && has_last_gameplay_) {
            renderer_.draw_faithful_indexed(api_, last_indexed_, last_palette_, viewport);
        } else {
            renderer_.draw_faithful_indexed(api_, overlay_base_.pixels, overlay_base_.palette, viewport);
        }
    }

public:
    // Shows a menu panel until an action is chosen (its index) or Back (-1).
    // Over gameplay the live picture stays underneath; otherwise the panel
    // sits on the launcher backdrop. Settings can be opened from it via
    // `settings_action`.
    int run_menu(skyroads::MenuView& view, bool over_gameplay, int settings_action = -1) {
        skyroads::UiCanvas canvas;
        input_.clear_edges();
        const bool previous_capture = ui_capture_;
        set_ui_capture(true);
        const std::uint64_t start = SDL_GetTicksNS();
        int result = -1;
        for (;;) {
            pump_events();
            if (quitting_) break;
            if (suspended_) {
                SDL_Delay(16);
                continue;
            }
            int width = 0;
            int height = 0;
            window_pixel_size(width, height);
            const float density = window_pixel_density();
            const int pw = std::clamp(width * 42 / 100, std::min(width, 420), std::min(width, 900));
            const int scale = std::max(1, pw / 260);
            const int ph = std::min(height, view.preferred_height(scale));
            const int px = (width - pw) / 2;
            const int py_top = (height - ph) / 2;
            using K = skyroads::LauncherInput::Kind;
            bool done = false;
            auto feed = [&](const skyroads::LauncherInput& in) {
                const skyroads::MenuResult r = view.handle(in);
                if (r.back) {
                    result = -1;
                    done = true;
                } else if (r.chosen >= 0 && r.chosen == settings_action) {
                    run_settings_overlay_from_game();
                    input_.clear_edges();
                    set_ui_capture(true);
                } else if (r.chosen >= 0) {
                    result = r.chosen;
                    done = true;
                }
            };
            for (const auto& e : take_ui_events()) {
                // Over gameplay the menu has its own panel-sized canvas; on
                // the backdrop it is drawn into a full-window canvas, so its
                // rows are already in window pixels.
                const float x = e.x * density - (over_gameplay ? float(px) : 0.0f);
                const float y = e.y * density - (over_gameplay ? float(py_top) : 0.0f);
                if (e.kind == UiEvent::Kind::Click) feed({K::Click, x, y});
                else if (e.kind == UiEvent::Kind::Motion) feed({K::Motion, x, y});
            }
            const std::pair<ProductAction, K> semantic[] = {
                {ProductAction::Up, K::Up}, {ProductAction::Down, K::Down},
                {ProductAction::Left, K::Left}, {ProductAction::Right, K::Right},
                {ProductAction::Confirm, K::Confirm}, {ProductAction::Jump, K::Confirm},
                {ProductAction::Back, K::Back}};
            for (const auto& [action, kind] : semantic) {
                if (!done && input_.consume_pressed(action)) feed({kind});
            }
            if (done) break;
            make_current();
            const double t = (SDL_GetTicksNS() - start) / 1e9;
            if (over_gameplay) {
                draw_overlay_background(width, height);
                if (canvas.width() != pw || canvas.height() != ph) canvas.resize(pw, ph);
                canvas.clear(skyroads::rgb(0x000000));
                view.draw(canvas, {0, 0, pw, ph}, t);
                renderer_.draw_rgba_canvas_region(
                    api_, canvas.pixels().data(), pw, ph, px, height - py_top - ph);
            } else {
                if (canvas.width() != width || canvas.height() != height) canvas.resize(width, height);
                canvas.vertical_gradient({0, 0, width, height}, skyroads::rgb(0x05061a), skyroads::rgb(0x1a0b2e));
                view.draw(canvas, {px, py_top, pw, ph}, t);
                renderer_.draw_rgba_canvas(api_, canvas.pixels().data(), width, height, width, height);
            }
            finish_present();
            SDL_Delay(8);
        }
        set_ui_capture(previous_capture);
        input_.clear_edges();
        resync_frame_clock();
        return result;
    }

    // After time spent outside the gameplay loop (a menu), restart frame
    // pacing from now instead of trying to catch up.
    void resync_frame_clock() {
        next_tick_ns_ = SDL_GetTicksNS();
        tick_remainder_ = 0;
        next_render_ns_ = next_tick_ns_;
    }

private:
    void run_settings_overlay_from_game() {
        if (!has_overlay_base_ && !has_last_gameplay_) return;
        skyroads::SettingsView view;
        view.set_title("SETTINGS");
        view.set_footer("Arrows or click to change   Esc Resume");
        view.set_items(make_setting_items(*settings_, extended_, display_refresh_hz_));
        skyroads::UiCanvas canvas;
        input_.clear_edges();
        const bool previous_capture = ui_capture_;
        set_ui_capture(true);
        const std::uint64_t start = SDL_GetTicksNS();
        for (;;) {
            pump_events();
            if (quitting_ || suspended_) {
                if (quitting_) break;
                SDL_Delay(16);
                continue;
            }
            int width = 0;
            int height = 0;
            window_pixel_size(width, height);
            const float density = window_pixel_density();
            const int pw = std::clamp(width * 62 / 100, std::min(width, 520), std::min(width, 1400));
            const int ph = std::clamp(height * 64 / 100, std::min(height, 400), std::min(height, 900));
            const int px = (width - pw) / 2;
            const int py_top = (height - ph) / 2;
            using K = skyroads::LauncherInput::Kind;
            bool close = false;
            auto feed = [&](const skyroads::LauncherInput& in) {
                const skyroads::SettingsResult r = view.handle(in);
                if (r.changed >= 0) {
                    apply_setting(view.items()[std::size_t(r.changed)]);
                    view.set_items(make_setting_items(*settings_, extended_, display_refresh_hz_));
                    notify_settings_changed();
                }
                close = close || r.close;
            };
            for (const auto& e : take_ui_events()) {
                const float x = e.x * density - float(px);
                const float y = e.y * density - float(py_top);
                if (e.kind == UiEvent::Kind::Click) {
                    feed({e.code == SDL_BUTTON_RIGHT ? K::Editor : K::Click, x, y});
                } else if (e.kind == UiEvent::Kind::Motion) {
                    feed({K::Motion, x, y});
                }
            }
            const std::pair<ProductAction, K> semantic[] = {
                {ProductAction::Up, K::Up}, {ProductAction::Down, K::Down},
                {ProductAction::Left, K::Left}, {ProductAction::Right, K::Right},
                {ProductAction::Confirm, K::Confirm}, {ProductAction::Jump, K::Confirm},
                {ProductAction::Back, K::Back}, {ProductAction::Overlay, K::Back}};
            for (const auto& [action, kind] : semantic) {
                if (input_.consume_pressed(action)) feed({kind});
            }
            if (close) break;
            make_current();
            draw_overlay_background(width, height);
            if (canvas.width() != pw || canvas.height() != ph) canvas.resize(pw, ph);
            canvas.clear(skyroads::rgb(0x000000));
            view.draw(canvas, {0, 0, pw, ph}, (SDL_GetTicksNS() - start) / 1e9, true);
            renderer_.draw_rgba_canvas_region(
                api_, canvas.pixels().data(), pw, ph, px, height - py_top - ph);
            finish_present();
            SDL_Delay(8);
        }
        set_ui_capture(previous_capture);
        input_.clear_edges();
        notify_settings_changed();
    }

    bool smoke_ = false;
    std::string capture_frame_;
public:
    struct FileChoice {
        std::string tag;
        std::string path;
    };

private:
    struct FileChoices {
        std::mutex mutex;
        std::vector<FileChoice> ready;
    };
    std::shared_ptr<FileChoices> file_choices_ = std::make_shared<FileChoices>();

    void show_file_dialog(std::string tag, const char* kind, const char* extension, const std::string& name,
                          bool save) {
        struct Request {
            std::shared_ptr<FileChoices> sink;
            std::string tag;
            std::string kind;
            std::string pattern;
            std::string location;
            SDL_DialogFileFilter filter{};
        };
        auto* r = new Request{file_choices_, std::move(tag), kind, extension, {}, {}};
        r->filter = {r->kind.c_str(), r->pattern.c_str()};
        if (save) {
            const char* documents = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
            r->location = (documents ? std::string(documents) : std::string()) + name;
        }
        const SDL_DialogFileCallback done = [](void* user, const char* const* files, int) {
            std::unique_ptr<Request> request(static_cast<Request*>(user));
            FileChoice choice{request->tag, files && files[0] ? std::string(files[0]) : std::string()};
            std::lock_guard<std::mutex> lock(request->sink->mutex);
            request->sink->ready.push_back(std::move(choice));
        };
        if (save) {
            SDL_ShowSaveFileDialog(done, r, window_, &r->filter, 1, r->location.c_str());
        } else {
            SDL_ShowOpenFileDialog(done, r, window_, &r->filter, 1, nullptr, false);
        }
    }

    const skyroads::UiCanvas* panel_ = nullptr;
    int panel_x_ = 0;
    int panel_y_ = 0;
public:
    void set_capture_after(std::uint64_t presents) { capture_skip_ = presents; }
    void set_window_size(int width, int height) { SDL_SetWindowSize(window_, width, height); }

    // Native open/save dialogs. They answer later (SDL calls back, possibly
    // from another thread); take_file_choice() hands the answers to the
    // main loop. An empty path means the dialog was cancelled.
    void ask_open_file(std::string tag, const char* kind, const char* extension) {
        show_file_dialog(std::move(tag), kind, extension, {}, false);
    }
    void ask_save_file(std::string tag, const char* kind, const char* extension, const std::string& name) {
        show_file_dialog(std::move(tag), kind, extension, name, true);
    }
    std::optional<FileChoice> take_file_choice() {
        std::lock_guard<std::mutex> lock(file_choices_->mutex);
        if (file_choices_->ready.empty()) return std::nullopt;
        FileChoice c = std::move(file_choices_->ready.front());
        file_choices_->ready.erase(file_choices_->ready.begin());
        return c;
    }
    // A UI panel composited over every present until cleared; window
    // pixels, top-left origin.
    void set_present_panel(const skyroads::UiCanvas* canvas, int x, int y) {
        panel_ = canvas;
        panel_x_ = x;
        panel_y_ = y;
    }
    void open_settings_over_gameplay() {
        run_settings_overlay_from_game();
        resync_frame_clock();
    }
    bool capture_written() const { return capture_written_; }
    void set_crt_strength(float strength) { renderer_.set_crt_strength(strength); }
private:
    std::uint64_t capture_skip_ = 0;
    bool capture_written_ = false;
    bool quitting_ = false;
    bool suspended_ = false;
    bool gameplay_active_ = false;
    std::uint64_t enhanced_gameplay_presentations_ = 0;
    bool enhanced_gameplay_diagnostic_reported_ = false;
    bool watch_installed_ = false;
    bool has_overlay_base_ = false;
    SDL_Window* window_ = nullptr;
    SDL_GLContext context_ = nullptr;
    skyroads::SdlGles3Api api_;
    skyroads::Gles3Renderer renderer_;
    skyroads::ProductSemanticInput input_;
    skyroads::ProductRuntimeSettings* settings_ = nullptr;
    std::function<void()> settings_changed_;
    std::function<void(bool)> suspension_changed_;
    skyroads::ProductUiSurface overlay_base_{};
    skyroads::AndroidTouchControls android_touch_;
    std::vector<OpenGamepad> gamepads_;
    std::array<
        std::size_t,
        static_cast<std::size_t>(ProductAction::Count)>
        touch_counts_{};
    std::array<
        std::uint64_t,
        static_cast<std::size_t>(ProductAction::Count)>
        touch_release_deadline_ns_{};
    std::uint64_t next_tick_ns_ = 0;
    std::uint64_t tick_remainder_ = 0;
    std::uint64_t next_render_ns_ = 0;
    double display_refresh_hz_ = 60.0;
    std::uint64_t performance_window_start_ns_ = 0;
    std::uint64_t performance_window_frames_ = 0;
    std::uint64_t performance_window_ticks_ = 0;
    double measured_fps_ = 0.0;
    double measured_tps_ = 0.0;
    bool intro_fade_interrupted_ = false;
    std::atomic<bool> terminate_requested_{false};
    std::atomic<bool> background_requested_{false};
    std::atomic<bool> foreground_requested_{false};
};

struct GameplayBridgeState {
    skyroads::GameplayState state{};
    bool has_state = false;
};

class SdlGameplayInput final
    : public skyroads::AppInputAdapter {
public:
    SdlGameplayInput(
        ProductPlatform& platform,
        const skyroads::DemoController& demo,
        GameplayBridgeState& bridge)
        : platform_(&platform),
          demo_(&demo),
          bridge_(&bridge) {}

    void set_demo_mode(bool enabled) {
        demo_mode_ = enabled;
    }

    skyroads::InputActions read_actions(
        std::uint64_t simulation_tick,
        const skyroads::GameplayState& live) override {
        (void)simulation_tick;
        platform_->pump_events();
        if (demo_mode_) {
            // Index DEMO.REC by the live position at this tick.
            return demo_->sample(live.position.x);
        }
        return platform_->input().gameplay_actions();
    }

    skyroads::InputActions read_actions(
        std::uint64_t simulation_tick) override {
        (void)simulation_tick;
        platform_->pump_events();
        if (demo_mode_) {
            return demo_->sample(
                bridge_->has_state
                ? bridge_->state.position.x
                : skyroads::kGameplayStart);
        }
        return platform_->input().gameplay_actions();
    }

    bool escape_requested(
        std::uint64_t displayed_frames) override {
        (void)displayed_frames;
        platform_->pump_events();
        if (platform_->quitting()) return true;
        if (demo_mode_) {
            return
                platform_->input().consume_pressed(
                    ProductAction::Back) ||
                platform_->input().consume_pressed(
                    ProductAction::Confirm) ||
                platform_->input().consume_pressed(
                    ProductAction::Jump);
        }
        return platform_->input().held(ProductAction::Back);
    }

    bool pause_requested() override {
        // The central overlay is modal inside the presentation adapter.
        // Returning true here would enter the target's key-poll busy loop.
        return false;
    }

    bool any_key_pressed() override {
        return
            platform_->input().held(ProductAction::Up) ||
            platform_->input().held(ProductAction::Down) ||
            platform_->input().held(ProductAction::Left) ||
            platform_->input().held(ProductAction::Right) ||
            platform_->input().held(ProductAction::Jump) ||
            platform_->input().held(ProductAction::Confirm) ||
            platform_->input().held(ProductAction::Back);
    }

private:
    ProductPlatform* platform_;
    const skyroads::DemoController* demo_;
    GameplayBridgeState* bridge_;
    bool demo_mode_ = false;
};

class SdlGameplayAudio final
    : public skyroads::AppAudioAdapter {
public:
    SdlGameplayAudio(
        const skyroads::SfxArchive& archive,
        SdlAudioOutput& output,
        const skyroads::ProductRuntimeSettings& settings)
        : gameplay_(archive),
          output_(&output),
          settings_(&settings) {
        gameplay_.set_backend(
            skyroads::GameplayAudioBackend::SoundBlaster);
    }

    bool sound_busy(
        const skyroads::GameplayState& state) const override {
        // Busy/not-busy is gameplay authority and is already represented by
        // the imported state's clock and sound_started_at.  Host mixer cursor
        // state must never change a bounce or SFX decision.
        return skyroads::gameplay_detail::timer_sound_playing(state);
    }

    void begin_level() {
        gameplay_.begin_level();
        output_->begin_sfx_timeline();
    }

    void advance_by(std::uint32_t logical_ticks) override {
        output_->advance_sfx_timeline(logical_ticks);
    }

    void emit_sfx(
        const skyroads::GameplaySfxEmission& emission) override {
        gameplay_.set_silence(settings_->muted);
        const skyroads::GameplayAudioCommandTape tape =
            gameplay_.dispatch(emission.event, emission.clock);
        skyroads::ProductSfxPlaybackOptions options;
        if (settings_->stereo) {
            options.spatial_mode =
                skyroads::ProductSfxSpatialMode::EqualPowerStereo;
            const std::int32_t centered =
                static_cast<std::int32_t>(emission.position.y) -
                0x8000;
            options.semantic_pan = std::clamp<std::int32_t>(
                centered, -skyroads::kProductSfxSemanticPanLimit,
                skyroads::kProductSfxSemanticPanLimit);
        }
        const skyroads::ProductAudioSubmitResult result =
            output_->submit_sfx(tape, options);
        if (result !=
            skyroads::ProductAudioSubmitResult::Accepted) {
            throw std::runtime_error(
                "SDL product audio rejected gameplay command tape: " +
                std::to_string(static_cast<unsigned>(result)));
        }
    }

private:
    skyroads::GameplayAudio gameplay_;
    SdlAudioOutput* output_;
    const skyroads::ProductRuntimeSettings* settings_;
};

// A pack map is drawn with the art of one of the base game's worlds; the
// scene is tagged with that world's first road (0..29).
std::size_t pack_scene_tag(int world) {
    return std::size_t(std::clamp(world, 0, skyroads::kPackWorlds - 1)) * 3u;
}

class SdlGameplayVideo final
    : public skyroads::AppVideoAdapter {
public:
    SdlGameplayVideo(
        ProductPlatform& platform,
        GameplayBridgeState& bridge)
        : platform_(&platform),
          bridge_(&bridge) {}


    void begin_level(
        std::size_t playable_level,
        std::size_t archive_index,
        std::size_t world,
        const skyroads::DecodedRoadLevel& level,
        const skyroads::TrekArchive& trek,
        const skyroads::GameplayVisualAssets& visuals,
        const skyroads::IndexedFrame& bootstrap,
        const skyroads::GameplayPalette& palette) override {
        playable_level_ = playable_level;
        archive_index_ = archive_index;
        world_ = world;
        visuals_ = &visuals;
        frame_ = bootstrap;
        palette_ = palette;
        game_palette_ = palette;
        picture_.begin_level(playable_level, world, level, trek, visuals, palette);
        // Road-end page pacing belongs only to the completed level.  Leaving
        // this set makes every normal page flip in the next level render an
        // extra frame and wait at the 36 Hz road-end cadence.
        road_end_active_ = false;
        platform_->set_gameplay_active(true);
        platform_->set_overlay_base(frame_, palette_);
    }

    void begin_game_scratch() override {}

    void reset_dashboard(
        const skyroads::GameplayDashboardReset& reset) override {
        (void)reset;
    }

    void reset_page() override {}

    void restore_background(
        const skyroads::GameplayBackgroundRestore& restore) override {
        (void)restore;
        if (visuals_ != nullptr) {
            frame_ = visuals_->base_frame(world_);
        }
    }

    void draw_gravity_indicator(
        const skyroads::GameplayGravityIndicator& indicator) override {
        (void)indicator;
    }

    uint16_t select_jump_pose(
        int16_t vertical_velocity,
        uint16_t height) override {
        return skyroads::GameplayPicture::jump_pose(vertical_velocity, height);
    }

    uint16_t select_turn_pose(
        uint16_t cross_road_coordinate) override {
        return skyroads::GameplayPicture::turn_pose(cross_road_coordinate);
    }

    void draw_opening_ship(
        const skyroads::GameplayOpeningShip& opening) override {
        const skyroads::FaithfulFrameResult result = picture_.render_opening(opening);
        update_enhanced_presentation(
            skyroads::initial_gameplay_state(picture_.config()), result, false);
        if (!platform_->enhanced_presentation()) {
            platform_->present_indexed(frame_, palette_);
        }
    }

    void palette_transition(
        skyroads::GameplayPaletteTransition transition,
        uint16_t ticks) override {
        skyroads::ProductUiSurface screen{
            frame_, palette_,
        };
        if (platform_->enhanced_presentation() && picture_.has_scenes()) {
            const std::size_t steps =
                std::max<std::size_t>(1u, ticks);
            std::uint64_t next_step_ns = SDL_GetTicksNS();
            for (std::size_t step = 0;
                 step <= steps && !platform_->quitting();
                 ++step) {
                const int percentage = static_cast<int>(
                    step * 100u / steps);
                skyroads::GameplayPalette faded = game_palette_;
                const int gain =
                    transition ==
                        skyroads::GameplayPaletteTransition::FadeIn
                    ? percentage
                    : 100 - percentage;
                for (auto& color : faded) {
                    color.red = static_cast<uint8_t>(
                        static_cast<int>(color.red) *
                        gain / 100);
                    color.green = static_cast<uint8_t>(
                        static_cast<int>(color.green) *
                        gain / 100);
                    color.blue = static_cast<uint8_t>(
                        static_cast<int>(color.blue) *
                        gain / 100);
                }
                platform_->present_gameplay(
                    frame_, faded, picture_.mesh(),
                    picture_.previous_scene(), picture_.current_scene(),
                    picture_.layers(), 1.0);
                platform_->pump_events();
                if (step != steps) {
                    next_step_ns +=
                        UINT64_C(1000000000) /
                        skyroads::kProductLogicalTicksPerSecond;
                    while (!platform_->quitting() &&
                           SDL_GetTicksNS() < next_step_ns) {
                        SDL_Delay(1);
                        platform_->pump_events();
                    }
                }
            }
            return;
        }
        platform_->fade_indexed(
            screen,
            transition ==
                skyroads::GameplayPaletteTransition::FadeIn,
            ticks);
    }

    void draw_gameplay_frame(
        const skyroads::GameplayState& state,
        bool sticky) override {
        sticky_ = sticky;
        bridge_->state = state;
        bridge_->has_state = true;
        const skyroads::FaithfulFrameResult result =
            picture_.render_state(state, sticky);
        update_enhanced_presentation(state, result, sticky);
    }

    void draw_gameplay_controls(
        const skyroads::GameplayState& state) override {
        (void)state;
        platform_->wait_until_next_outer_frame(
            [&](double alpha) {
                present(alpha);
            });
    }

    void begin_road_end() override {
        road_end_active_ = true;
    }

    void switch_pages(uint16_t visible_page) override {
        visible_page_ = visible_page;
        if (!road_end_active_) return;
        present(1.0);
        SDL_DelayNS(
            UINT64_C(1000000000) /
            skyroads::kProductLogicalTicksPerSecond);
        platform_->pump_events();
    }

    void initialize_completion_screen() override {
        // ega_init() changes no framebuffer pixels in the original VGA path.
        // Keep the final gameplay page intact beneath the message.
    }

    void draw_completion_message(
        const skyroads::GameplayCompletionDisplay& display,
        const char* text) override {
        (void)display;
        (void)text;
        // The recorded VGA target leaves the final road-end page unchanged.
        // Its parent text call does not produce an observable A000 page
        // change in this executable/path.
        platform_->set_overlay_base(frame_, palette_);
        // Completion is still the final gameplay page.  Route it through the
        // same presentation selector as road-end frames so enhanced mode
        // keeps its geometry, HUD, ship, and palette transition alive until
        // the product flow actually takes ownership of the next menu.
        completion_enhanced_presentations_ +=
            present(1.0) ? 1u : 0u;
    }

    void delay_ticks(uint16_t ticks) override {
        if (platform_->smoke()) {
            platform_->pump_events();
            return;
        }
        const std::uint64_t deadline =
            SDL_GetTicksNS() +
            UINT64_C(1000000000) * ticks /
                skyroads::kProductLogicalTicksPerSecond;
        while (!platform_->quitting() &&
               SDL_GetTicksNS() < deadline) {
            platform_->pump_events();
            completion_enhanced_presentations_ +=
                present(1.0) ? 1u : 0u;
            SDL_Delay(8);
        }
    }

    void end_level() {
        platform_->set_gameplay_active(false);
    }

    std::uint64_t completion_enhanced_presentations() const {
        return completion_enhanced_presentations_;
    }

    // Presents the last drawn state, interpolated by alpha (replay player).
    bool present_frame(double alpha) { return present(alpha); }

    void smoke_draw_both_paths() {
        if (!picture_.has_scenes()) {
            throw std::logic_error(
                "SDL smoke has no gameplay scene");
        }
        platform_->present_indexed(frame_, palette_);
        platform_->present_enhanced_for_smoke(
            picture_.mesh(), picture_.previous_scene(), picture_.current_scene(),
            picture_.layers());
    }

private:
    void update_enhanced_presentation(
        const skyroads::GameplayState& state,
        const skyroads::FaithfulFrameResult& result,
        bool sticky) {
        frame_ = result.pixels;
        palette_ = result.palette;
        picture_.update_enhanced(state, result, sticky, visible_page_);
        add_android_menu_button(picture_.layers());
        platform_->set_overlay_base(frame_, palette_);
    }

    static void add_android_menu_button(skyroads::ProductEnhancedRasterLayers& layers) {
        (void)layers;
#if defined(SKYROADS_PRODUCT_DEFAULT_ENHANCED)
        // A discoverable Android-only replacement for the former invisible
        // top-screen F1 zone.  It is a 40 logical-pixel (>48 dp on the
        // supported landscape layouts) top-right button drawn above the HUD.
        constexpr std::size_t left = 288;
        constexpr std::size_t top = 4;
        constexpr std::size_t size = 28;
        for (std::size_t y = top; y < top + size; ++y) {
            for (std::size_t x = left; x < left + size; ++x) {
                const bool border = x == left || y == top ||
                    x + 1 == left + size || y + 1 == top + size;
                const bool menu_line =
                    x >= left + 6 && x < left + size - 6 &&
                    ((y >= top + 7 && y < top + 10) ||
                     (y >= top + 13 && y < top + 16) ||
                     (y >= top + 19 && y < top + 22));
                const std::size_t at = y * skyroads::kFaithfulWidth + x;
                layers.foreground[at] = border ? 67 : menu_line ? 61 : 64;
                layers.overlay_mask[at] = 1;
            }
        }
        layers.overlay_visible = true;
#endif
    }

    bool present(double alpha) {
        if (picture_.has_scenes()) {
            return platform_->present_gameplay(
                frame_, palette_, picture_.mesh(),
                picture_.previous_scene(), picture_.current_scene(),
                picture_.layers(), alpha);
        }
        platform_->present_indexed(frame_, palette_);
        return false;
    }

    ProductPlatform* platform_;
    GameplayBridgeState* bridge_;
    std::size_t playable_level_ = 0;
    std::size_t archive_index_ = 0;
    std::size_t world_ = 0;
    const skyroads::GameplayVisualAssets* visuals_ = nullptr;
    skyroads::IndexedFrame frame_{};
    skyroads::GameplayPalette palette_{};
    skyroads::GameplayPalette game_palette_{};
    skyroads::GameplayPicture picture_;
    bool road_end_active_ = false;
    std::uint64_t completion_enhanced_presentations_ = 0;
    uint16_t visible_page_ = 0;
    bool sticky_ = false;
};

// intro.c loads INTRO.LZS as: background (1 palette), flash (2 palettes),
// then TITLES credit cards (2 fade palettes each). TITLES is an edition
// compile-time constant: 7 in the 1993 release, 8 in the 1994-era builds.
bool intro_geometry_valid(const ProductUiAssets& assets) {
    return assets.intro.size() >= 3 &&
        assets.intro_palettes.size() == 3u + 2u * (assets.intro.size() - 2u);
}

skyroads::ProductUiSurface make_intro_animation_surface(
    const ProductUiAssets& assets,
    const skyroads::IntroAnimation& animation) {
    if (!intro_geometry_valid(assets)) {
        throw std::runtime_error(
            "INTRO.LZS decoded stream count differs");
    }
    // Do not compose this through make_intro_background_surface(): that
    // briefly nests two 320x200 surfaces on the SDL entry thread's stack.
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.intro[0], 0, false);
    if (animation.palette.size() > surface.palette.size()) {
        throw std::runtime_error(
            "ANIM.LZS palette exceeds indexed output");
    }
    surface.palette.fill({});
    for (std::size_t index = 0;
         index < animation.palette.size(); ++index) {
        surface.palette[index] = animation.palette[index];
    }
    return surface;
}

skyroads::ProductUiSurface make_intro_card_surface(
    const ProductUiAssets& assets,
    std::size_t stream_index) {
    if (!intro_geometry_valid(assets) ||
        stream_index == 0 || stream_index >= assets.intro.size()) {
        throw std::out_of_range(
            "intro card stream is out of range");
    }
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.intro[0], 0, false);
    skyroads::product_ui_draw_archive(
        surface, assets.intro[stream_index],
        stream_index == 1 ? 50 : 160, true);
    return surface;
}

void install_ui_palette_band(
    skyroads::ProductUiSurface& surface,
    const std::vector<skyroads::PicturePaletteColor>& palette,
    std::size_t base) {
    if (base > surface.palette.size() ||
        palette.size() > surface.palette.size() - base) {
        throw std::out_of_range(
            "product UI raw palette band exceeds 256 entries");
    }
    for (std::size_t index = 0; index < palette.size(); ++index) {
        surface.palette[base + index] = palette[index];
    }
}

skyroads::ProductUiSurface make_main_menu_fade_surface(
    const ProductUiAssets& assets,
    const skyroads::IntroAnimation& animation,
    std::size_t time,
    std::optional<std::size_t> cursor = std::nullopt) {
    if (!intro_geometry_valid(assets) ||
        assets.main_menu.size() != 1 ||
        assets.main_menu[0].pictures.size() != 3 ||
        time > 50 ||
        (cursor && *cursor >= 3)) {
        throw std::runtime_error(
            "main-menu source asset geometry differs");
    }
    skyroads::ProductUiSurface surface =
        make_intro_animation_surface(
            assets, animation);
    // Recreate the background left by the completed/skipped ANIM stream.
    // The final authored patch restores the original background while
    // ANIM's complete live DAC remains installed.
    for (const auto& frame : animation.frames) {
        skyroads::paint_intro_animation_frame(
            surface.pixels.data(), surface.pixels.size(), frame);
    }
    skyroads::product_ui_draw_picture(
        surface, assets.intro[1].pictures[0], 50, true);
    install_ui_palette_band(
        surface, assets.intro_palettes[2], 50);
    // SDL's Android entry thread has a materially smaller stack than the
    // desktop process. Keep this optional full-screen saved background off
    // that stack; it is only needed when restoring a cursor's transparent
    // pixels and does not affect the indexed composition itself.
    std::unique_ptr<skyroads::IndexedFrame> menu_background;
    if (cursor) {
        menu_background = std::make_unique<skyroads::IndexedFrame>(
            surface.pixels);
    }
    skyroads::product_ui_draw_picture(
        surface, assets.intro[2].pictures[0], 160, true);
    skyroads::product_ui_install_palette(
        surface, assets.main_menu[0], 190);

    const int percentage =
        static_cast<int>(time * 100u / 50u);
    const auto& from = assets.intro_palettes[3];
    const auto& to = assets.intro_palettes[4];
    if (from.size() != to.size()) {
        throw std::runtime_error(
            "main-menu fade palette pair differs");
    }
    for (std::size_t index = 0; index < from.size(); ++index) {
        auto interpolate = [percentage](
                               uint8_t first,
                               uint8_t second) {
            return static_cast<uint8_t>(
                static_cast<int>(first) +
                (static_cast<int>(second) -
                 static_cast<int>(first)) *
                    percentage / 100);
        };
        surface.palette[160u + index] = {
            interpolate(from[index].red, to[index].red),
            interpolate(from[index].green, to[index].green),
            interpolate(from[index].blue, to[index].blue),
        };
    }
    if (cursor) {
        // main_menu() does not alpha-composite a new cursor over the
        // previous VGA image.  Its init_mix(bkgrpic, VGA, 1, 0) copies the
        // private background wherever the selected PICT contains local
        // index zero.  This erases portions of fadepic that lie inside the
        // cursor rectangle; ordinary transparent drawing is only
        // accidentally equivalent for the first menu item.
        const skyroads::IndexedPicture& picture =
            assets.main_menu[0].pictures[*cursor];
        for (std::size_t row = 0; row < picture.lines; ++row) {
            const std::size_t destination =
                static_cast<std::size_t>(
                    picture.destination_offset) +
                row * skyroads::kFaithfulWidth;
            if (destination > surface.pixels.size() ||
                picture.line_length >
                    surface.pixels.size() - destination) {
                throw std::out_of_range(
                    "main-menu cursor exceeds 320x200");
            }
            const std::size_t source =
                row * picture.line_length;
            for (std::size_t column = 0;
                 column < picture.line_length; ++column) {
                const uint8_t local =
                    picture.pixels[source + column];
                surface.pixels[destination + column] =
                    local == 0u
                    ? (*menu_background)[destination + column]
                    : static_cast<uint8_t>(190u + local);
            }
        }
    }
    return surface;
}

skyroads::ProductUiSurface make_main_menu_surface(
    const ProductUiAssets& assets,
    const skyroads::IntroAnimation& animation,
    std::size_t cursor) {
    return make_main_menu_fade_surface(
        assets, animation, 50, cursor);
}

skyroads::ProductUiSurface make_main_menu_exit_surface(
    const ProductUiAssets& assets,
    const skyroads::IntroAnimation& animation,
    std::size_t cursor,
    std::size_t time) {
    if (time > 36) {
        throw std::out_of_range(
            "main-menu exit fade time exceeds FADE_TIME");
    }
    skyroads::ProductUiSurface surface =
        make_main_menu_surface(assets, animation, cursor);
    // menu_palette is initialized from ANIM's complete palette before
    // main_menu() loads its background, flash, and cursor bands.  The
    // separately allocated text-fade palettes affect the live DAC only; they
    // do not replace menu_palette[160..189], which fade(menu_palette, ...)
    // restores on exit.
    surface.palette.fill({});
    for (std::size_t index = 0;
         index < animation.palette.size(); ++index) {
        surface.palette[index] = animation.palette[index];
    }
    install_ui_palette_band(
        surface, assets.intro_palettes[0], 0);
    install_ui_palette_band(
        surface, assets.intro_palettes[2], 50);
    skyroads::product_ui_install_palette(
        surface, assets.main_menu[0], 190);
    const int percentage =
        static_cast<int>(time * 100u / 36u);
    for (auto& color : surface.palette) {
        auto fade = [percentage](uint8_t component) {
            return static_cast<uint8_t>(
                static_cast<int>(component) +
                -static_cast<int>(component) *
                    percentage / 100);
        };
        color.red = fade(color.red);
        color.green = fade(color.green);
        color.blue = fade(color.blue);
    }
    return surface;
}

skyroads::ProductUiSurface make_settings_surface(
    const ProductUiAssets& assets,
    const skyroads::ProductFlow& flow) {
    if (assets.settings.size() != 2) {
        throw std::runtime_error(
            "SETMENU.LZS decoded stream count differs");
    }
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.settings[0], 200, false);
    skyroads::product_ui_install_palette(
        surface, assets.settings[1], 250);
    const std::size_t cursor = flow.settings_cursor();
    if (assets.settings[1].pictures.size() != 10 ||
        cursor >= 5) {
        throw std::runtime_error(
            "SETMENU.LZS cursor picture geometry differs");
    }
    for (std::size_t index = 0; index < 5; ++index) {
        const bool selected =
            index == std::min<std::size_t>(
                flow.config().control_device, 2u) ||
            index == std::min<std::size_t>(
                flow.config().silence, 1u) + 3u;
        if (selected) {
            skyroads::product_ui_draw_picture(
                surface,
                assets.settings[1].pictures[index + 5u],
                250, true);
        }
    }
    skyroads::product_ui_draw_picture(
        surface, assets.settings[1].pictures[cursor],
        250, true);
    return surface;
}

skyroads::ProductUiSurface make_help_surface(
    const ProductUiAssets& assets,
    std::size_t page) {
    if (page >= assets.help.size()) {
        throw std::out_of_range(
            "help page is out of range");
    }
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.help[page], 200, false);
    return surface;
}

skyroads::ProductUiSurface make_level_surface(
    const ProductUiAssets& assets,
    const skyroads::ProductFlow& flow,
    bool draw_cursor = true) {
    if (assets.level_select.size() != 2) {
        throw std::runtime_error(
            "GOMENU.LZS decoded stream count differs");
    }
    skyroads::ProductUiSurface surface;
    skyroads::product_ui_draw_archive(
        surface, assets.level_select[0], 0, false);
    skyroads::product_ui_install_palette(
        surface, assets.level_select[1], 240);
    if (assets.level_select[1].pictures.size() != 1) {
        throw std::runtime_error(
            "GOMENU.LZS completion marker geometry differs");
    }
    const std::size_t selected = flow.selected_level();
    for (std::size_t level = 0;
         level < skyroads::kProductLevelCount; ++level) {
        const std::size_t within = level % 15u;
        const uint32_t marker_x =
            112u + (level >= 15u ? 160u : 0u);
        const uint32_t marker_y =
            14u + static_cast<uint32_t>(within / 3u) * 39u +
            static_cast<uint32_t>(within % 3u) * 9u;
        const uint16_t completions =
            std::min<uint16_t>(
                flow.config().road_completed[level], 7u);
        for (uint16_t count = 0;
             count < completions; ++count) {
            skyroads::product_ui_draw_picture_at(
                surface,
                assets.level_select[1].pictures[0],
                marker_y * 320u + marker_x +
                    static_cast<uint32_t>(count) * 7u,
                240, false);
        }
    }

    if (draw_cursor) {
        // Original draw_road_cursor: a 48x9 hollow border positioned over
        // the selected road slot.  Palette index WORLD_COLOR+1 is index 1.
        const std::size_t within = selected % 15u;
        const int x = 62 + (selected >= 15u ? 160 : 0);
        const int y =
            12 + static_cast<int>(within / 3u) * 39 +
            static_cast<int>(within % 3u) * 9;
        skyroads::product_ui_rect(surface, x, y, 48, 1, 1);
        skyroads::product_ui_rect(surface, x, y + 8, 48, 1, 1);
        skyroads::product_ui_rect(surface, x, y + 1, 1, 7, 1);
        skyroads::product_ui_rect(surface, x + 47, y + 1, 1, 7, 1);
    }
    return surface;
}

skyroads::ProductUiSurface make_level_fade_surface(
    const ProductUiAssets& assets,
    const skyroads::ProductFlow& flow,
    std::size_t time,
    bool draw_cursor = false) {
    if (time > 36) {
        throw std::out_of_range(
            "level-select fade time exceeds FADE_TIME");
    }
    skyroads::ProductUiSurface surface =
        make_level_surface(assets, flow, draw_cursor);
    const int percentage =
        static_cast<int>(time * 100u / 36u);
    for (auto& color : surface.palette) {
        color.red = static_cast<uint8_t>(
            static_cast<int>(color.red) * percentage / 100);
        color.green = static_cast<uint8_t>(
            static_cast<int>(color.green) * percentage / 100);
        color.blue = static_cast<uint8_t>(
            static_cast<int>(color.blue) * percentage / 100);
    }
    return surface;
}

skyroads::ProductUiSurface make_level_exit_surface(
    const ProductUiAssets& assets,
    const skyroads::ProductFlow& flow,
    std::size_t time) {
    if (time > 36) {
        throw std::out_of_range(
            "level-select exit time exceeds FADE_TIME");
    }
    skyroads::ProductUiSurface surface =
        make_level_surface(assets, flow, true);
    const int percentage =
        static_cast<int>(time * 100u / 36u);
    for (auto& color : surface.palette) {
        auto fade = [percentage](uint8_t component) {
            return static_cast<uint8_t>(
                static_cast<int>(component) +
                -static_cast<int>(component) *
                    percentage / 100);
        };
        color.red = fade(color.red);
        color.green = fade(color.green);
        color.blue = fade(color.blue);
    }
    return surface;
}

skyroads::ProductGameResult product_game_result(
    const skyroads::ProductRunResult& result) {
    const uint16_t value =
        result.game.result.target_return_value();
    if (value > static_cast<uint16_t>(
                    skyroads::ProductGameResult::Abort)) {
        throw std::runtime_error(
            "gameplay returned an unknown product result");
    }
    return static_cast<skyroads::ProductGameResult>(value);
}

// Platform callbacks are routed to whichever game session is active, so the
// window and GL context survive switching between library entries.
struct SessionHooks {
    std::function<void()> settings_changed;
    std::function<void(bool)> suspension_changed;
};

class ProductApplication {
public:
    ProductApplication(
        const ProductOptions& options,
        ProductPersistence& persistence,
        ProductContent content,
        skyroads::ProductConfig config,
        skyroads::ProductRuntimeSettings& settings,
        ProductPlatform& platform,
        SessionHooks& hooks)
        : options_(options),
          persistence_(&persistence),
          content_(std::move(content)),
          settings_(settings),
          platform_(platform),
          hooks_(&hooks),
          input_(
              platform_, content_.demo(), bridge_),
          video_(platform_, bridge_),
          audio_(
              content_.sfx(), content_.music(),
              content_.intro_sample(),
              !options.no_audio),
          gameplay_audio_(
              content_.sfx(), audio_, settings_),
          flow_(
              config, content_.ui().help.size(),
              content_.music().song_count()) {
        audio_.set_muted(settings_.muted);
        hooks_->settings_changed = [this]() { settings_changed(); };
        hooks_->suspension_changed = [this](bool suspended) {
            audio_.set_suspended(suspended);
        };
        // The callback receives this as userdata, so install it only after
        // the complete application member graph has been constructed.
        audio_.start();
    }

    ~ProductApplication() {
        hooks_->settings_changed = nullptr;
        hooks_->suspension_changed = nullptr;
    }

    ProductApplication(const ProductApplication&) = delete;
    ProductApplication& operator=(const ProductApplication&) = delete;

    // Edition content id, written into recorded runs.
    void set_content_id(std::string id) { content_id_ = std::move(id); }

    void set_demo_gating(skyroads::DemoGating gating,
                         std::vector<uint8_t> order_screen) {
        demo_ = std::move(gating);
        order_screen_bytes_ = std::move(order_screen);
    }

    int run() {
        if (options_.smoke_frames != 0) {
            return run_smoke();
        }
        if (options_.replay || !options_.replay_file.empty()) {
            std::shared_ptr<const skyroads::RunRecord> run = options_.replay;
            if (!run) {
                auto loaded = skyroads::load_run(options_.replay_file);
                if (!loaded) {
                    std::cerr << "skyroads: not a readable run: " << options_.replay_file << '\n';
                    return 1;
                }
                run = std::make_shared<const skyroads::RunRecord>(std::move(*loaded));
            }
            start_road_music();
            if (!run->map.empty()) {
                // A pack map's run plays on that map.
                const skyroads::Pack* pack = options_.pack.get();
                std::size_t index = pack ? pack->maps.size() : 0;
                for (std::size_t k = 0; pack && k < pack->maps.size(); ++k) {
                    if (pack->maps[k].id == run->map) index = k;
                }
                if (pack == nullptr || index == pack->maps.size()) {
                    std::cerr << "skyroads: this run belongs to a pack map; open it from its pack\n";
                    return 1;
                }
                watch_replay(*run, pack_map(index));
            } else if (run->road >= 1 && run->road <= skyroads::kPlayableLevelCount) {
                watch_replay(*run, game_road(run->road - 1u));
            }
            if (persistent_writes_enabled()) persistence_->save_runtime_settings(settings_);
            return 0;
        }
        if (options_.pack) {
            // A pack, from the chosen map.
            const int status = play_pack(options_.start_road ? options_.start_road - 1u : 0u);
            if (persistent_writes_enabled()) persistence_->save_runtime_settings(settings_);
            return status;
        }
        if (options_.start_road != 0) {
            // Launcher play (and --road): the native road loop.
            const int status = play_roads(options_.start_road);
            if (persistent_writes_enabled()) {
                persistence_->save_config(flow_.config());
                persistence_->save_runtime_settings(settings_);
            }
            return status;
        }
        apply_effects(flow_.start());
        bool has_last_screen = false;
        skyroads::ProductFlowScreen last_screen = skyroads::ProductFlowScreen::Intro;
        while (!platform_.quitting() &&
               flow_.screen() !=
                   skyroads::ProductFlowScreen::Exit) {
            const skyroads::ProductFlowScreen screen =
                flow_.screen();
            if (screen ==
                skyroads::ProductFlowScreen::Intro) {
                const bool skipped = show_intro();
                main_menu_entry_pending_ = skipped;
                apply_effects(flow_.finish_intro(skipped));
                has_last_screen = false;
                continue;
            }
            if (screen ==
                skyroads::ProductFlowScreen::AttractGameplay) {
                const auto result = run_road(
                    true, 0,
                    std::numeric_limits<std::uint64_t>::max());
                apply_effects(flow_.finish_game(
                    product_game_result(result)));
                has_last_screen = false;
                continue;
            }
            if (screen ==
                skyroads::ProductFlowScreen::PlayerGameplay) {
                const bool preview =
                    demo_.active() &&
                    flow_.selected_level() >= demo_.full_roads;
                const auto result = run_road(
                    false, flow_.selected_level(),
                    std::numeric_limits<std::uint64_t>::max(),
                    preview);
                if (!preview && !options_.playtest &&
                    persistent_writes_enabled() &&
                    !persistence_->directory().empty()) {
                    skyroads::RoadStats stats(persistence_->directory() / "stats.json");
                    stats.record(
                        flow_.selected_level(),
                        result.game.result.exit ==
                            skyroads::GameplaySessionExit::RoadCompleted,
                        result.game.session.physics_ticks);
                    stats.save();
                }
                if (preview) {
                    // sky2.c: a show_level_only preview always ends with
                    // the order-information screen of the edition.
                    show_order_screen();
                    apply_effects(flow_.finish_game(
                        skyroads::ProductGameResult::Abort));
                } else {
                    apply_effects(flow_.finish_game(
                        product_game_result(result)));
                }
                level_select_game_return_pending_ = true;
                has_last_screen = false;
                continue;
            }

            skyroads::ProductUiSurface surface =
                surface_for_screen(screen);
            platform_.set_overlay_base(
                surface.pixels, surface.palette);
            if (screen ==
                    skyroads::ProductFlowScreen::MainMenu &&
                main_menu_entry_pending_) {
                show_main_menu_entry();
                main_menu_entry_pending_ = false;
                last_screen = screen;
                has_last_screen = true;
                continue;
            } else if (screen ==
                           skyroads::ProductFlowScreen::LevelSelect &&
                       level_select_game_return_pending_) {
                show_level_select_game_return();
                level_select_game_return_pending_ = false;
                last_screen = screen;
                has_last_screen = true;
                continue;
            } else if (screen ==
                           skyroads::ProductFlowScreen::LevelSelect &&
                       level_select_entry_pending_) {
                show_level_select_entry();
                level_select_entry_pending_ = false;
                last_screen = screen;
                has_last_screen = true;
                continue;
            } else if (!has_last_screen || last_screen != screen) {
                platform_.fade_indexed(surface, true, 9);
                last_screen = screen;
                has_last_screen = true;
            } else {
                platform_.present_indexed(
                    surface.pixels, surface.palette);
            }
            platform_.pump_events();
            if (platform_.input().consume_pressed(
                    ProductAction::Overlay)) {
                platform_.run_settings_overlay(surface);
                settings_changed();
            }
            const skyroads::ProductTickInput command =
                platform_.input().consume_flow_input();
            if (command.pressed) {
                if (screen ==
                        skyroads::ProductFlowScreen::MainMenu &&
                    command.command ==
                        skyroads::ProductFlowInput::Confirm &&
                    flow_.main_menu_cursor() == 0) {
                    show_main_menu_exit();
                    level_select_entry_pending_ = true;
                }
                if (screen ==
                        skyroads::ProductFlowScreen::LevelSelect &&
                    command.command ==
                        skyroads::ProductFlowInput::Confirm &&
                    demo_.active() &&
                    flow_.selected_level() >= demo_.preview_roads) {
                    // intro.c road menu: RET on a road the demo does not
                    // include shows the order screen and stays in the menu.
                    show_order_screen();
                    has_last_screen = false;
                    continue;
                }
                if (screen ==
                        skyroads::ProductFlowScreen::LevelSelect &&
                    command.command ==
                        skyroads::ProductFlowInput::Confirm) {
                    show_level_select_exit();
                }
                const auto effects =
                    flow_.input(command, next_random());
                apply_effects(effects);
                if (screen ==
                    skyroads::ProductFlowScreen::Settings) {
                    settings_.muted =
                        flow_.config().muted();
                    settings_changed();
                }
                has_last_screen = flow_.screen() == screen;
                if (has_last_screen) {
                    last_screen = screen;
                }
            }
            SDL_Delay(8);
        }
        if (persistent_writes_enabled()) {
            persistence_->save_config(flow_.config());
            persistence_->save_runtime_settings(settings_);
        }
        return 0;
    }

private:

    void show_level_select_game_return() {
        skyroads::ProductUiSurface surface =
            make_level_fade_surface(
                content_.ui(), flow_, 0, false);
        {
            platform_.fade_indexed(
                make_level_surface(content_.ui(), flow_),
                true, 36);
            surface = make_level_surface(content_.ui(), flow_);
        }
        platform_.set_overlay_base(
            surface.pixels, surface.palette);
    }

    void show_level_select_exit() {
        skyroads::ProductUiSurface surface =
            make_level_exit_surface(
                content_.ui(), flow_, 0);
        platform_.present_indexed(
            surface.pixels, surface.palette);
        {
            std::uint64_t deadline = SDL_GetTicksNS();
            for (std::size_t time = 1; time <= 36; ++time) {
                deadline += UINT64_C(1000000000) /
                    skyroads::kProductLogicalTicksPerSecond;
                while (!platform_.quitting() &&
                       SDL_GetTicksNS() < deadline) {
                    platform_.pump_events();
                    SDL_Delay(1);
                }
                surface = make_level_exit_surface(
                    content_.ui(), flow_, time);
                platform_.present_indexed(
                    surface.pixels, surface.palette);
            }
        }
    }

    void show_level_select_entry() {
        skyroads::ProductUiSurface surface =
            make_main_menu_exit_surface(
                content_.ui(), content_.animation(), 0, 36);
        {
            std::uint64_t deadline = SDL_GetTicksNS();
            for (std::size_t time = 0; time <= 36; ++time) {
                surface = make_level_fade_surface(
                    content_.ui(), flow_, time, time == 36u);
                platform_.present_indexed(
                    surface.pixels, surface.palette);
                deadline += UINT64_C(1000000000) /
                    skyroads::kProductLogicalTicksPerSecond;
                while (!platform_.quitting() &&
                       SDL_GetTicksNS() < deadline) {
                    platform_.pump_events();
                    SDL_Delay(1);
                }
            }
        }
        platform_.set_overlay_base(
            surface.pixels, surface.palette);
    }

    void show_main_menu_exit() {
        skyroads::ProductUiSurface surface =
            make_main_menu_exit_surface(
                content_.ui(), content_.animation(),
                flow_.main_menu_cursor(), 0);
        platform_.present_indexed(
            surface.pixels, surface.palette);
        {
            std::uint64_t deadline = SDL_GetTicksNS();
            for (std::size_t time = 1; time <= 36; ++time) {
                deadline += UINT64_C(1000000000) /
                    skyroads::kProductLogicalTicksPerSecond;
                while (!platform_.quitting() &&
                       SDL_GetTicksNS() < deadline) {
                    platform_.pump_events();
                    SDL_Delay(1);
                }
                surface = make_main_menu_exit_surface(
                    content_.ui(), content_.animation(),
                    flow_.main_menu_cursor(), time);
                platform_.present_indexed(
                    surface.pixels, surface.palette);
            }
        }
    }

    void show_main_menu_entry() {
        skyroads::ProductUiSurface surface =
            make_main_menu_fade_surface(
                content_.ui(), content_.animation(), 0);
        {
            std::uint64_t deadline = SDL_GetTicksNS();
            for (std::size_t time = 0; time <= 50; ++time) {
                surface = make_main_menu_fade_surface(
                    content_.ui(), content_.animation(), time);
                platform_.present_indexed(
                    surface.pixels, surface.palette);
                deadline += UINT64_C(1000000000) /
                    skyroads::kProductLogicalTicksPerSecond;
                while (!platform_.quitting() &&
                       SDL_GetTicksNS() < deadline) {
                    platform_.pump_events();
                    SDL_Delay(1);
                }
            }
        }
        surface = make_main_menu_surface(
            content_.ui(), content_.animation(),
            flow_.main_menu_cursor());
        platform_.set_overlay_base(
            surface.pixels, surface.palette);
        platform_.present_indexed(
            surface.pixels, surface.palette);
    }

    bool wait_intro_ticks(
        const skyroads::ProductUiSurface& surface,
        uint16_t ticks) {
        const std::uint64_t duration =
            UINT64_C(1000000000) * ticks /
            skyroads::kProductLogicalTicksPerSecond;
        const std::uint64_t deadline =
            SDL_GetTicksNS() + duration;
        while (!platform_.quitting() &&
               SDL_GetTicksNS() < deadline) {
            platform_.present_indexed(
                surface.pixels, surface.palette);
            platform_.pump_events();
            if (platform_.input().consume_pressed(
                    ProductAction::Overlay)) {
                platform_.run_settings_overlay(surface);
                continue;
            }
            if (platform_.input().consume_flow_input().pressed) {
                return true;
            }
            SDL_Delay(2);
        }
        return platform_.quitting();
    }

    bool leave_intro(
        const skyroads::ProductUiSurface& surface,
        bool skipped) {
        audio_.stop_intro_sample();
        // intro.c preserves the live animation/background framebuffer when
        // Esc is set and main_menu(draw=0) composites directly over it.
        // Only the uninterrupted intro takes the full palette fade-out.
        if (!skipped) {
            platform_.fade_indexed(surface, false, 36);
        }
        return skipped;
    }

    bool show_intro() {
        skyroads::ProductUiSurface surface =
            make_intro_animation_surface(
                content_.ui(), content_.animation());
        platform_.set_overlay_base(
            surface.pixels, surface.palette);
        // intro.c uses FADE_TIME (36 timer ticks) here.
        platform_.fade_indexed(surface, true, 36);
        if (wait_intro_ticks(surface, 24)) {
            return leave_intro(surface, true);
        }
        audio_.play_intro_sample();
        if (wait_intro_ticks(surface, 64 - 18 - 9)) {
            return leave_intro(surface, true);
        }

        // The recovered source advances each of the 100 ANIM frames every
        // two 36 Hz timer ticks.  Patches paint into one persistent 320x200
        // canvas with a fixed VGA pitch.
        std::size_t patch_frame_index = 0;
        for (std::size_t frame_index = 0;
             frame_index < content_.animation().frames.size();
             ++frame_index) {
            const auto& animation_frame =
                content_.animation().frames[frame_index];
            // intro.c flattens only loaded pictures into ani[].  Authored
            // frame numbers with zero patches therefore consume no
            // FRAME_TIME interval.
            if (animation_frame.patches.empty()) continue;
            // intro.c waits for FRAME_TIME before drawing the first patch of
            // each new animation frame, including frame zero.
            if (wait_intro_ticks(surface, 2)) {
                return leave_intro(surface, true);
            }
            skyroads::paint_intro_animation_frame(
                surface.pixels.data(),
                surface.pixels.size(),
                animation_frame);
            platform_.set_overlay_base(
                surface.pixels, surface.palette);
            ++patch_frame_index;
        }
        // intro.c leaves the restored background visible for 36*2 ticks
        // before beginning the scan-line logo flash.
        if (wait_intro_ticks(surface, 36 * 2)) {
            return leave_intro(surface, true);
        }

        // INTRO.LZS carries one flash and TITLES title/fade cards.  Keep the
        // target record order and a short 36 Hz fade/hold cadence; the
        // original scanline mix is deliberately represented as indexed
        // whole-frame fades at this portable presentation boundary.
        for (std::size_t stream = 1;
             stream < content_.ui().intro.size(); ++stream) {
            surface = make_intro_card_surface(
                content_.ui(), stream);
            platform_.set_overlay_base(
                surface.pixels, surface.palette);
            platform_.fade_indexed(surface, true, 9);
            if (wait_intro_ticks(surface, 18)) {
                return leave_intro(surface, true);
            }
            platform_.fade_indexed(surface, false, 9);
        }
        audio_.stop_intro_sample();
        return platform_.quitting();
    }

    skyroads::ProductUiSurface surface_for_screen(
        skyroads::ProductFlowScreen screen) const {
        switch (screen) {
        case skyroads::ProductFlowScreen::MainMenu:
            return make_main_menu_surface(
                content_.ui(), content_.animation(),
                flow_.main_menu_cursor());
        case skyroads::ProductFlowScreen::Settings:
            return make_settings_surface(
                content_.ui(), flow_);
        case skyroads::ProductFlowScreen::Help:
            return make_help_surface(
                content_.ui(), flow_.help_page());
        case skyroads::ProductFlowScreen::LevelSelect:
            return make_level_surface(
                content_.ui(), flow_);
        default:
            throw std::logic_error(
                "product screen has no static menu surface");
        }
    }

    void apply_effects(
        const skyroads::ProductFlowEffects& effects) {
        for (const auto& effect : effects) {
            switch (effect.kind) {
            case skyroads::ProductFlowEffectKind::PlaySong: {
                trace_song("flow", effect.value);
                const auto result =
                    audio_.start_song(effect.value);
                if (result !=
                    skyroads::ProductMusicSubmitResult::Accepted) {
                    throw std::runtime_error(
                        "product music command queue rejected song");
                }
                break;
            }
            case skyroads::ProductFlowEffectKind::SaveConfig:
                if (persistent_writes_enabled()) {
                    persistence_->save_config(flow_.config());
                }
                break;
            case skyroads::ProductFlowEffectKind::Quit:
                return;
            default:
                // Drawing and gameplay effects are represented by the flow's
                // typed current screen and handled by the outer product loop.
                break;
            }
        }
    }

    void show_order_screen() {
        if (order_screen_bytes_.empty()) return;
        skyroads::ProductUiSurface surface;
        const skyroads::PictureArchive archive =
            skyroads::decode_picture_archive(order_screen_bytes_);
        skyroads::product_ui_draw_archive(surface, archive, 0, false);
        platform_.fade_indexed(surface, true, 18);
        platform_.input().clear_edges();
        // order_info1(): xgetch() waits for any key.
        while (!platform_.quitting()) {
            platform_.pump_events();
            if (platform_.input().any_held_or_pressed()) break;
            platform_.present_indexed(surface.pixels, surface.palette);
            SDL_Delay(16);
        }
        platform_.fade_indexed(surface, false, 18);
        platform_.input().clear_edges();
    }

    enum class RoadEnd { Completed, Crashed, Restart, Quit };

    // What is being played: one of the game's 30 roads, or a pack map
    // (its own road, drawn with the art of one of the base game's worlds).
    struct RoadSource {
        std::uint32_t number = 1;       // 1-based: road 1..30, or position in the pack
        std::size_t scene_tag = 0;      // 0..29: the road (game) or the world's first road (pack)
        std::shared_ptr<const skyroads::DecodedRoadLevel> level;  // pack map; null = game road
        std::size_t world = 0;
        bool final_road = false;
        std::string map;                // pack map id; empty = game road
        std::string title;              // "Road 7" or the map's name
        // The map's own background (its world replaced); null = the game's art.
        std::shared_ptr<const skyroads::GameplayVisualAssets> visuals;

        bool pack() const { return level != nullptr; }
        // Stats key: "7" for a game road, the map id for a pack map.
        std::string stats_key() const { return pack() ? map : std::to_string(number); }
    };

    RoadSource game_road(std::size_t playable) const {
        RoadSource s;
        s.number = static_cast<std::uint32_t>(playable + 1u);
        s.scene_tag = playable;
        s.world = skyroads::product_world_for_level(playable);
        s.final_road = playable + 1u == skyroads::kPlayableLevelCount;
        s.title = "Road " + std::to_string(playable + 1u);
        return s;
    }

    RoadSource pack_map(std::size_t index) const {
        const skyroads::Pack& pack = *options_.pack;
        const skyroads::PackMap& map = pack.maps.at(index);
        RoadSource s;
        s.number = static_cast<std::uint32_t>(index + 1u);
        s.world = std::size_t(std::clamp(map.look.world, 0, skyroads::kPackWorlds - 1));
        s.scene_tag = pack_scene_tag(map.look.world);
        auto level = std::make_shared<skyroads::DecodedRoadLevel>();
        level->archive_index = index + 1u;
        level->config = map.road.config;
        level->palette = map.road.palette;
        level->rows = map.road.rows;
        s.level = std::move(level);
        s.final_road = index + 1u == pack.maps.size();
        s.map = map.id;
        s.title = map.name;
        const auto picture = options_.pack_pictures.find(map.id);
        if (picture != options_.pack_pictures.end()) {
            s.visuals = std::make_shared<const skyroads::GameplayVisualAssets>(
                content_.gameplay().visuals().with_world(s.world, picture->second));
        }
        return s;
    }

    skyroads::DecodedRoadLevel level_of(const RoadSource& source) const {
        if (source.level) return *source.level;
        return content_.gameplay().roads().decode(
            skyroads::road_archive_index_for_playable(source.number - 1u));
    }

    // One road through the native RoadRun, frame by frame. Between frames
    // Esc opens the pause menu (the original aborted immediately).
    RoadEnd drive_road(const RoadSource& source, bool show_level_only,
                       skyroads::ProductRunResult& result,
                       std::optional<skyroads::RunRecord>& record) {
        platform_.input().clear_edges();
        gameplay_audio_.begin_level();
        input_.set_demo_mode(false);
        bridge_.has_state = false;
        skyroads::ProductRunRequest request;
        request.playable_level = source.scene_tag;
        request.show_level_only = show_level_only;
        request.adjust_jumps = true;  // sky2.c enables it globally
        request.control_device = gameplay_control_device();
        if (source.pack()) {
            request.road = source.level;
            request.world = source.world;
            request.final_road = source.final_road;
            request.visuals = source.visuals;
        }
        // Every real run is recorded (a demo's preview is not a run).
        std::optional<skyroads::RunRecorder> recorder;
        if (!show_level_only) {
            recorder.emplace(source.number, level_of(source), request.adjust_jumps, content_id_, source.map);
            request.tick_observer = &*recorder;
        }
        skyroads::ProductRoadDriver driver(
            content_.gameplay(), request, input_, video_, gameplay_audio_);
        driver.open();
        RoadEnd end = RoadEnd::Crashed;
        bool stopped = false;
        while (!platform_.quitting()) {
            if (platform_.input().consume_pressed(ProductAction::Back)) {
                skyroads::MenuView menu;
                menu.set_title("PAUSED");
                menu.set_subtitle(source.title);
                menu.set_actions({"Resume", source.pack() ? "Restart map" : "Restart road", "Settings",
                                  source.pack() ? "Quit to the pack" : "Quit to roads"});
                const int choice = platform_.run_menu(menu, true, 2);
                if (choice == 1 || choice == 3) {
                    end = choice == 1 ? RoadEnd::Restart : RoadEnd::Quit;
                    stopped = true;
                    driver.abort();
                }
                if (platform_.quitting()) break;
                if (stopped) break;
            }
            if (!driver.frame(false)) break;
        }
        if (platform_.quitting()) driver.abort();
        if (!stopped && !platform_.quitting()) driver.close();
        result = driver.result();
        record.reset();
        if (recorder) {
            recorder->finish(result.game.result);
            record = recorder->record();
        }
        video_.end_level();
        platform_.input().clear_edges();
        if (stopped) return end;
        if (platform_.quitting()) return RoadEnd::Quit;
        return result.game.result.exit == skyroads::GameplaySessionExit::RoadCompleted
            ? RoadEnd::Completed : RoadEnd::Crashed;
    }

    // What the finish changed in this installation's records.
    struct FinishRecords {
        std::uint32_t previous_best = 0;  // ticks; 0 = first finish
        bool new_best = false;
    };

    enum class ResultsChoice { Retry, Next, Back };

    // The launcher's road loop for a game: crash restarts the road, the
    // finish shows the results, Esc pauses. Runs are recorded; the fastest
    // finish of each road is kept automatically.
    int play_roads(std::size_t road) {
        apply_effects(flow_.restore_level_select(static_cast<uint16_t>(road - 1u)));
        auto confirm = [&]() {
            skyroads::ProductTickInput in;
            in.command = skyroads::ProductFlowInput::Confirm;
            in.pressed = true;
            apply_effects(flow_.input(in, next_random()));  // road music
        };
        confirm();
        const bool keep_records = !options_.playtest && persistent_writes_enabled() &&
                                  !persistence_->directory().empty();
        while (!platform_.quitting()) {
            const std::size_t level = flow_.selected_level();
            const bool preview =
                demo_.active() && level >= static_cast<std::size_t>(demo_.full_roads);
            const RoadSource source = game_road(level);
            skyroads::ProductRunResult result;
            std::optional<skyroads::RunRecord> record;
            const RoadEnd end = drive_road(source, preview, result, record);
            if (end == RoadEnd::Restart) continue;  // music keeps playing
            const bool completed = end == RoadEnd::Completed;
            FinishRecords records;
            if (!preview && keep_records && end != RoadEnd::Quit) {
                records = keep_run(source, completed, result, record);
            }
            if (end == RoadEnd::Quit || preview) {
                if (preview) show_order_screen();
                apply_effects(flow_.finish_game(skyroads::ProductGameResult::Abort));
                break;
            }
            apply_effects(flow_.finish_game(product_game_result(result)));
            if (persistent_writes_enabled()) persistence_->save_config(flow_.config());
            if (!completed) continue;  // RestartPlayerLevel: same road, same song
            if (options_.playtest) break;
            if (!keep_records) record.reset();
            const ResultsChoice choice = show_results(source, result, records, record);
            if (choice == ResultsChoice::Retry) {
                confirm();
            } else if (choice == ResultsChoice::Next) {
                skyroads::ProductTickInput down;
                down.command = skyroads::ProductFlowInput::Down;
                down.pressed = true;
                apply_effects(flow_.input(down, next_random()));
                confirm();
            } else {
                break;
            }
        }
        return 0;
    }

    // Starts road music the way the original level select does.
    void start_road_music() {
        apply_effects(flow_.restore_level_select(0));
        skyroads::ProductTickInput in;
        in.command = skyroads::ProductFlowInput::Confirm;
        in.pressed = true;
        apply_effects(flow_.input(in, next_random()));
    }

    // A pack, map after map from `first` (0-based): crash restarts the
    // map, the finish shows the results with Next map.
    int play_pack(std::size_t first) {
        const skyroads::Pack& pack = *options_.pack;
        if (pack.maps.empty()) return 0;
        start_road_music();
        const bool keep_records = !options_.playtest && persistent_writes_enabled() &&
                                  !persistence_->directory().empty();
        std::size_t index = std::min(first, pack.maps.size() - 1);
        while (!platform_.quitting()) {
            const RoadSource source = pack_map(index);
            skyroads::ProductRunResult result;
            std::optional<skyroads::RunRecord> record;
            const RoadEnd end = drive_road(source, false, result, record);
            if (end == RoadEnd::Restart) continue;
            if (end == RoadEnd::Quit) break;
            const bool completed = end == RoadEnd::Completed;
            FinishRecords records;
            if (keep_records) records = keep_run(source, completed, result, record);
            if (!completed) continue;  // a crash restarts the map
            if (options_.playtest) break;
            if (!keep_records) record.reset();
            const ResultsChoice choice = show_results(source, result, records, record);
            if (choice == ResultsChoice::Next) ++index;
            else if (choice != ResultsChoice::Retry) break;
        }
        return 0;
    }

    // The replay player: the recorded run in the full gameplay view
    // (faithful or enhanced, as set), with pause, 0.25x-4x, seeking and
    // single steps. Esc leaves.
    void watch_replay(const skyroads::RunRecord& run, const RoadSource& source) {
        const std::size_t playable = source.scene_tag;
        const std::size_t archive = source.pack() ? 0u : skyroads::road_archive_index_for_playable(playable);
        const std::size_t world = source.world;
        const skyroads::ProductResources& resources = content_.gameplay();
        const skyroads::DecodedRoadLevel level = level_of(source);
        const skyroads::RunCheck check = skyroads::check_run(run, level);
        if (!check.ok) {
            SDL_Log("replay not shown: %s (tick %u)", check.problem.c_str(), unsigned(check.tick));
            return;
        }
        skyroads::ReplayPlayback playback(run, level);
        const skyroads::GameplayVisualAssets& art = source.visuals ? *source.visuals : resources.visuals();
        auto begin = [&]() {
            video_.begin_level(playable, archive, world, level, resources.trek(), art,
                               art.base_frame(world), art.palette(level.palette, world));
        };

        std::string title = source.title;
        std::string outcome = "Crashed";
        if (run.completed()) {
            outcome = "Finished " + skyroads::RoadStats::format_ticks(run.finish_ticks);
        } else if (run.exit == skyroads::RunExit::Aborted) {
            outcome = "Stopped";
        }

        skyroads::ReplayBar bar;
        skyroads::UiCanvas canvas;
        platform_.input().clear_edges();
        platform_.set_ui_capture(true);
        (void)platform_.take_ui_events();
        std::uint64_t last = SDL_GetTicksNS();
        std::uint64_t last_input = last;
        bool done = false;
        while (!done && !platform_.quitting()) {
            platform_.pump_events();
            int width = 0;
            int height = 0;
            platform_.window_pixel_size(width, height);
            const float density = platform_.window_pixel_density();
            const int margin = std::max(8, height / 60);
            const int bw = std::max(std::min(width - 2 * margin, 360),
                                    std::min(width - 2 * margin, std::max(640, width * 7 / 10)));
            const int bh = skyroads::ReplayBar::height_for(bw);
            const int bx = (width - bw) / 2;
            const int by = height - bh - margin;
            const double tick_seconds = 1.0 / skyroads::kGameTicksPerSecond;
            using Hit = skyroads::ReplayBarHit::Kind;
            auto act = [&](Hit kind, double fraction) {
                switch (kind) {
                case Hit::PlayPause: playback.toggle_pause(); break;
                case Hit::Seek: playback.seek(fraction * playback.length()); break;
                case Hit::Slower: playback.slower(); break;
                case Hit::Faster: playback.faster(); break;
                case Hit::Close: done = true; break;
                case Hit::None: break;
                }
            };
            for (const auto& e : platform_.take_ui_events()) {
                last_input = SDL_GetTicksNS();
                if (e.kind != UiEvent::Kind::Click) continue;
                const skyroads::ReplayBarHit hit =
                    bar.hit(e.x * density - float(bx), e.y * density - float(by));
                act(hit.kind, hit.fraction);
            }
            auto pressed = [&](ProductAction a) {
                if (!platform_.input().consume_pressed(a)) return false;
                last_input = SDL_GetTicksNS();
                return true;
            };
            if (pressed(ProductAction::Back)) done = true;
            if (pressed(ProductAction::Confirm) | pressed(ProductAction::Jump)) playback.toggle_pause();
            const double seek_ticks = 5.0 * skyroads::kGameTicksPerSecond;
            if (pressed(ProductAction::Left)) {
                if (playback.paused()) playback.step(-1);
                else playback.seek(playback.position() - seek_ticks);
            }
            if (pressed(ProductAction::Right)) {
                if (playback.paused()) playback.step(1);
                else playback.seek(playback.position() + seek_ticks);
            }
            if (pressed(ProductAction::Up)) playback.faster();
            if (pressed(ProductAction::Down)) playback.slower();
            if (pressed(ProductAction::Overlay)) {
                platform_.open_settings_over_gameplay();
                platform_.set_ui_capture(true);
                last = SDL_GetTicksNS();
            }
            if (done) break;

            const std::uint64_t now = SDL_GetTicksNS();
            playback.advance(double(now - last) / 1e9);
            last = now;
            playback.sync([&](const skyroads::GameplayState& state, bool sticky, bool fresh) {
                if (fresh) begin();
                video_.draw_gameplay_frame(state, sticky);
            });

            // The bar hides while playing untouched.
            const bool show_bar = playback.paused() || now - last_input < UINT64_C(3000000000);
            if (show_bar) {
                if (canvas.width() != bw || canvas.height() != bh) canvas.resize(bw, bh);
                skyroads::ReplayBarState st;
                st.title = title;
                st.seconds = playback.position() * tick_seconds;
                st.length = playback.length() * tick_seconds;
                st.paused = playback.paused();
                st.ended = playback.at_end();
                char speed[16];
                std::snprintf(speed, sizeof speed, "%gx", playback.speed());
                st.speed = speed;
                st.outcome = outcome;
                bar.draw(canvas, {0, 0, bw, bh}, st);
                platform_.set_present_panel(&canvas, bx, by);
            }
            video_.present_frame(playback.alpha());
            platform_.set_present_panel(nullptr, 0, 0);

            // Pace to the display (presentation may not wait for vsync).
            const double hz = std::max(60.0, platform_.display_refresh_hz());
            const std::uint64_t frame_ns = std::uint64_t(1e9 / hz);
            const std::uint64_t spent = SDL_GetTicksNS() - now;
            if (spent < frame_ns) SDL_DelayNS(frame_ns - spent);
        }
        platform_.set_ui_capture(false);
        platform_.input().clear_edges();
        video_.end_level();
        platform_.resync_frame_clock();
    }


    // Stats and replays for one finished or crashed run.
    FinishRecords keep_run(const RoadSource& source, bool completed,
                           const skyroads::ProductRunResult& result,
                           const std::optional<skyroads::RunRecord>& record) {
        FinishRecords out;
        const std::filesystem::path dir = persistence_->directory();
        try {
            skyroads::RoadStats stats(dir / "stats.json");
            out.previous_best = stats.road(source.stats_key()).best_ticks;
            out.new_best = stats.record(source.stats_key(), completed, result.game.session.physics_ticks);
            stats.save();
        } catch (const std::exception& error) {
            SDL_Log("road stats not saved: %s", error.what());
        }
        if (record) {
            try {
                skyroads::RunLibrary runs(dir);
                runs.add_recent(*record);
                if (runs.offer_best(*record)) {
                    SDL_Log("best run of %s kept (%u ticks)", skyroads::run_slot(*record).c_str(),
                            unsigned(record->finish_ticks));
                }
            } catch (const std::exception& error) {
                SDL_Log("replay not saved: %s", error.what());
            }
        }
        return out;
    }

    ResultsChoice show_results(const RoadSource& source, const skyroads::ProductRunResult& result,
                               const FinishRecords& records,
                               const std::optional<skyroads::RunRecord>& record) {
        const std::uint32_t ticks = result.game.session.physics_ticks;
        skyroads::MenuView menu;
        if (source.pack()) menu.set_title(source.final_road ? "PACK COMPLETED" : "MAP COMPLETED");
        else menu.set_title(source.final_road ? "THE END" : "ROAD COMPLETED");
        menu.set_subtitle(source.title);
        if (records.new_best) {
            menu.set_highlight(records.previous_best ? "New best time!" : "First finish!");
        }
        std::vector<skyroads::MenuLine> lines;
        lines.push_back({"Time", skyroads::RoadStats::format_ticks(ticks), skyroads::rgb(0x6fff9a)});
        if (records.previous_best && !records.new_best) {
            const std::uint32_t best = records.previous_best;
            const double delta = (double(ticks) - double(best)) / skyroads::kGameTicksPerSecond;
            char text[32];
            std::snprintf(text, sizeof text, "+%.2f s", delta);
            lines.push_back({"Best", skyroads::RoadStats::format_ticks(best), skyroads::rgb(0x9ea3d6)});
            lines.push_back({"Behind best", text, skyroads::rgb(0xffc24f)});
        }
        const auto& state = result.game.session.gameplay;
        lines.push_back({"Fuel left", std::to_string(state.fuel * 100u / skyroads::kMaxFuel) + "%",
                         skyroads::rgb(0xf2f2ff)});
        lines.push_back({"Oxygen left", std::to_string(state.oxygen * 100u / skyroads::kMaxOxy) + "%",
                         skyroads::rgb(0xf2f2ff)});
        menu.set_lines(std::move(lines));

        enum class Item { Retry, Next, Watch, Save, Back };
        std::vector<Item> items = {Item::Retry};
        if (!source.final_road) items.push_back(Item::Next);
        if (record) items.push_back(Item::Watch);
        if (record) items.push_back(Item::Save);
        items.push_back(Item::Back);
        bool saved = false;
        for (;;) {
            std::vector<std::string> labels;
            for (Item item : items) {
                switch (item) {
                case Item::Retry: labels.push_back("Retry"); break;
                case Item::Next: labels.push_back(source.pack() ? "Next map" : "Next road"); break;
                case Item::Watch: labels.push_back("Watch replay"); break;
                case Item::Save: labels.push_back(saved ? "Replay saved" : "Save replay"); break;
                case Item::Back: labels.push_back(source.pack() ? "Back to the pack" : "Back to roads"); break;
                }
            }
            menu.set_actions(std::move(labels));
            const int choice = platform_.run_menu(menu, false);
            if (choice < 0 || platform_.quitting()) return ResultsChoice::Back;
            switch (items[std::size_t(choice)]) {
            case Item::Retry: return ResultsChoice::Retry;
            case Item::Next: return ResultsChoice::Next;
            case Item::Back: return ResultsChoice::Back;
            case Item::Watch:
                watch_replay(*record, source);
                menu.set_cursor(std::size_t(choice));
                break;
            case Item::Save:
                if (!saved) {
                    try {
                        const auto file = skyroads::RunLibrary(persistence_->directory()).save(*record);
                        SDL_Log("replay saved: %s", file.string().c_str());
                        saved = true;
                    } catch (const std::exception& error) {
                        SDL_Log("replay not saved: %s", error.what());
                    }
                }
                menu.set_cursor(std::size_t(choice));
                break;
            }
        }
    }

    skyroads::ProductRunResult run_road(
        bool attract,
        std::size_t playable_level,
        std::uint64_t maximum_frames,
        bool show_level_only = false
        ) {
        platform_.input().clear_edges();
        gameplay_audio_.begin_level();
        input_.set_demo_mode(attract);
        bridge_.has_state = false;
        skyroads::ProductRunRequest request;
        request.playable_level = playable_level;
        request.attract = attract;
        request.show_level_only = show_level_only;
        request.maximum_displayed_frames = maximum_frames;
        // sky2.c enables the original mid-air jump correction globally
        // before entering the product loop.  Leaving ProductRunRequest's
        // test-friendly default here disabled a real part of player motion.
        request.adjust_jumps =
            true;
        request.control_device =
            attract
            ? skyroads::GameplayControlDevice::Demo
            : gameplay_control_device();
        const skyroads::ProductRunResult result =
            skyroads::run_product_level(
                content_.gameplay(), request,
                input_, video_, gameplay_audio_);
        video_.end_level();
        platform_.input().clear_edges();
        return result;
    }

    skyroads::GameplayControlDevice
    gameplay_control_device() const {
        switch (flow_.config().control_device) {
        case 1:
            return skyroads::GameplayControlDevice::Joystick;
        case 2:
            return skyroads::GameplayControlDevice::Mouse;
        default:
            return skyroads::GameplayControlDevice::Keyboard;
        }
    }

    void settings_changed() {
        audio_.set_muted(settings_.muted);
        if (persistent_writes_enabled()) {
            persistence_->save_runtime_settings(settings_);
        }
    }

    bool persistent_writes_enabled() const {
        return options_.smoke_frames == 0
            ;
    }

    uint16_t next_random() {
        random_ = random_ * UINT32_C(1103515245) + 12345u;
        return static_cast<uint16_t>(random_ >> 16);
    }

    int run_smoke() {
        trace("smoke-begin");
        if (content_.animation().frames.size() != 100u ||
            content_.animation().patch_count() != 221u) {
            throw std::runtime_error(
                "intro animation smoke shape differs");
        }
        skyroads::ProductUiSurface intro =
            make_intro_animation_surface(
                content_.ui(), content_.animation());
        for (const auto& frame : content_.animation().frames) {
            skyroads::paint_intro_animation_frame(
                intro.pixels.data(), intro.pixels.size(), frame);
        }
        trace("smoke-intro-painted");
        audio_.play_intro_sample();
        const auto music_result = audio_.start_song(1);
        trace("smoke-music-started");
        if (music_result !=
            skyroads::ProductMusicSubmitResult::Accepted) {
            throw std::runtime_error(
                "smoke music command was rejected");
        }
        constexpr std::uint64_t attract_frames = 8;
        const skyroads::ProductRunResult attract =
            run_road(true, 0, attract_frames);
        trace("smoke-attract-done");
        const skyroads::ProductRunResult player =
            run_road(
                false, options_.smoke_level,
                options_.smoke_frames);
        trace("smoke-player-done");
        video_.smoke_draw_both_paths();
        trace("smoke-draws-one");
        platform_.smoke_recreate_context();
        trace("smoke-context-recreated");
        if (audio_.suspension_transitions() != 2 ||
            audio_.suspended()) {
            throw std::runtime_error(
                "background/foreground audio lifecycle differs");
        }
        video_.smoke_draw_both_paths();
        trace("smoke-draws-two");

        // One tick per displayed frame.
        const std::uint64_t expected_attract_ticks = attract_frames;
        if (attract.archive_index != 0 ||
            attract.world != 0 ||
            attract.simulation_ticks != expected_attract_ticks) {
            throw std::runtime_error(
                "deterministic attract smoke differs: archive=" +
                std::to_string(attract.archive_index) +
                " world=" + std::to_string(attract.world) +
                " ticks=" +
                std::to_string(attract.simulation_ticks) +
                " expected_ticks=" +
                std::to_string(expected_attract_ticks));
        }
        if (player.archive_index !=
                options_.smoke_level + 1u ||
            player.displayed_frames != options_.smoke_frames) {
            throw std::runtime_error(
                "deterministic player smoke differs");
        }
        if (audio_.enabled()) {
            const std::uint64_t deadline =
                SDL_GetTicksNS() + UINT64_C(500000000);
            while ((audio_.render_batches() == 0 ||
                    audio_.intro_frames_rendered() == 0) &&
                   !audio_.callback_failed() &&
                   SDL_GetTicksNS() < deadline) {
                platform_.pump_events();
                SDL_Delay(2);
            }
            trace("smoke-audio-checked");
            if (audio_.callback_failed()) {
                throw std::runtime_error(
                    "SDL audio stream callback failed");
            }
            if (audio_.render_batches() == 0) {
                throw std::runtime_error(
                    "SDL audio callback was not requested");
            }
            if (audio_.intro_frames_rendered() == 0) {
                throw std::runtime_error(
                    "intro PCM did not reach the SDL audio callback");
            }
        }
        audio_.stop_intro_sample();
        trace("smoke-before-record");
        std::cout
            << "SKYROADS_SDL_SMOKE_V1"
            << " level=" << (options_.smoke_level + 1u)
            << " archive=" << player.archive_index
            << " frames=" << player.displayed_frames
            << " ticks=" << player.simulation_ticks
            << " attract_archive=" << attract.archive_index
            << " attract_ticks=" << attract.simulation_ticks
            << " draws=faithful+enhanced"
            << " context_generations="
            << platform_.context_generation()
            << " audio="
            << (audio_.enabled() ? "stream" : "disabled")
            << " assets=27"
            << std::endl;
        trace("smoke-after-record");
        return 0;
    }

    ProductOptions options_;
    ProductPersistence* persistence_;
    ProductContent content_;
    skyroads::ProductRuntimeSettings& settings_;
    ProductPlatform& platform_;
    SessionHooks* hooks_;
    skyroads::DemoGating demo_;
    std::vector<uint8_t> order_screen_bytes_;
    std::string content_id_;
    GameplayBridgeState bridge_;
    SdlGameplayInput input_;
    SdlGameplayVideo video_;
    SdlAudioOutput audio_;
    SdlGameplayAudio gameplay_audio_;
    skyroads::ProductFlow flow_;
    uint32_t random_ = UINT32_C(0x534B5952);
    bool main_menu_entry_pending_ = false;
    bool main_menu_confirm_held_ = false;
    bool level_select_entry_pending_ = false;
    bool level_select_game_return_pending_ = false;
};

class SdlLifetime {
public:
    explicit SdlLifetime(bool audio) {
#if defined(_WIN32)
        SDL_SetHint(SDL_HINT_OPENGL_ES_DRIVER, "1");
        SDL_SetHint(SDL_HINT_VIDEO_FORCE_EGL, "1");
#endif
        SDL_InitFlags flags =
            SDL_INIT_VIDEO | SDL_INIT_GAMEPAD;
        if (audio) flags |= SDL_INIT_AUDIO;
        if (!SDL_Init(flags)) {
            fail_sdl("SDL_Init");
        }
#if defined(_WIN32)
        // ANGLE loads D3D11 dynamically.  Keep the backend module resident
        // for the process lifetime so late driver-worker completion cannot
        // jump into an unloaded d3d11.dll while SDL releases EGL.
        d3d11_process_pin_ = SDL_LoadObject("d3d11.dll");
        if (d3d11_process_pin_ == nullptr) {
            fail_sdl("SDL_LoadObject (d3d11.dll)");
        }
#endif
    }

    ~SdlLifetime() {
        SDL_Quit();
        // d3d11_process_pin_ is intentionally not unloaded.  Windows releases
        // the process-lifetime reference after every SDL/ANGLE worker is gone.
    }

private:
#if defined(_WIN32)
    void* d3d11_process_pin_ = nullptr;
#endif
};

// Read-only provider over SDL's I/O layer. On Android this reads data
// packaged in the APK's assets/ tree, which std::filesystem cannot see.
class SdlAssetProvider final : public skyroads::AssetProvider {
public:
    explicit SdlAssetProvider(std::string directory)
        : directory_(std::move(directory)) {
        SDL_EnumerateDirectory(
            directory_.c_str(),
            [](void* user, const char*, const char* name) -> SDL_EnumerationResult {
                auto* self = static_cast<SdlAssetProvider*>(user);
                try {
                    self->files_.emplace(skyroads::normalize_asset_name(name), name);
                } catch (const std::exception&) {
                }
                return SDL_ENUM_CONTINUE;
            },
            this);
    }
    std::vector<skyroads::AssetEntry> list() const override {
        std::vector<skyroads::AssetEntry> out;
        for (const auto& [key, raw] : files_) out.push_back({key, 0});
        return out;
    }
    bool exists(const std::string& name) const override {
        return files_.count(skyroads::normalize_asset_name(name)) != 0;
    }
    bool read(const std::string& name, std::vector<std::uint8_t>& out) const override {
        const auto it = files_.find(skyroads::normalize_asset_name(name));
        out.clear();
        if (it == files_.end()) return false;
        const std::string path = directory_.empty() ? it->second : directory_ + "/" + it->second;
        std::size_t size = 0;
        void* data = SDL_LoadFile(path.c_str(), &size);
        if (data == nullptr) {
            throw std::runtime_error("cannot read " + path + ": " + SDL_GetError());
        }
        out.assign(static_cast<const std::uint8_t*>(data),
                   static_cast<const std::uint8_t*>(data) + size);
        SDL_free(data);
        return true;
    }
    std::string describe() const override { return "sdl:" + directory_; }
    std::filesystem::path location() const override { return directory_; }
    bool empty() const { return files_.empty(); }

private:
    std::string directory_;
    std::map<std::string, std::string> files_;
};

// Packaged distributions: assets/games/<name>/ (private test builds), or a
// single distribution at the asset root (the Forged packaging).
void register_packaged_distributions(skyroads::GameLibrary& library) {
#if defined(SKYROADS_PRODUCT_PACKAGED_ASSETS)
    std::vector<std::string> folders;
    SDL_EnumerateDirectory(
        "games",
        [](void* user, const char*, const char* name) -> SDL_EnumerationResult {
            static_cast<std::vector<std::string>*>(user)->push_back(name);
            return SDL_ENUM_CONTINUE;
        },
        &folders);
    for (const auto& folder : folders) {
        auto provider = std::make_shared<SdlAssetProvider>("games/" + folder);
        if (!provider->empty() && provider->exists("ROADS.LZS")) {
            library.add_external(provider, "apk:games/" + folder);
        }
    }
    auto root = std::make_shared<SdlAssetProvider>(std::string());
    if (root->exists("ROADS.LZS")) library.add_external(root, "apk:assets");
#else
    (void)library;
#endif
}

struct LaunchTarget {
    std::shared_ptr<const skyroads::AssetProvider> provider;
    std::filesystem::path data_dir;
    std::string title;
    const skyroads::EditionProfile* profile = nullptr;
    std::string content_id;
};

std::shared_ptr<const skyroads::AssetProvider> open_distribution(
    const std::string& spec) {
    const auto bang = spec.find("!/");
    if (bang != std::string::npos) {
        return skyroads::open_zip_provider(
            spec.substr(0, bang), spec.substr(bang + 2));
    }
    if (std::filesystem::is_directory(spec)) {
        return skyroads::open_directory_provider(spec);
    }
    // A ZIP: mount the first folder that holds a distribution.
    for (const auto& prefix : skyroads::zip_directory_prefixes(spec)) {
        auto provider = std::shared_ptr<const skyroads::AssetProvider>(
            skyroads::open_zip_provider(spec, prefix));
        if (provider->exists("ROADS.LZS")) return provider;
    }
    throw std::runtime_error("no SkyRoads distribution found in " + spec);
}

int run_game_session(
    const ProductOptions& options,
    ProductPlatform& platform,
    skyroads::ProductRuntimeSettings& settings,
    SessionHooks& hooks,
    const std::filesystem::path& shared_root,
    const LaunchTarget& target) {
    skyroads::ProviderAssetReader reader(target.provider);
    ProductPersistence persistence(target.data_dir, shared_root);
    const skyroads::ProductConfig config =
        persistence.load_config(reader);
    if (!settings.muted && config.muted()) {
        settings.muted = true;
    }
    ProductContent content = ProductContent::load(reader);
    trace("content-loaded");
    platform.set_window_title(
        target.title.empty() ? "SkyRoads Definitive"
                             : target.title + " - SkyRoads Definitive");
    ProductApplication application(
        options, persistence, std::move(content), config,
        settings, platform, hooks);
    application.set_content_id(target.content_id);
    if (target.profile != nullptr && target.profile->demo.active()) {
        std::vector<uint8_t> order;
        (void)target.provider->read(target.profile->demo.order_screen, order);
        application.set_demo_gating(target.profile->demo, std::move(order));
    }
    trace("application-constructed");
    return application.run();
}

// Turns a pack map's look into the world picture it is drawn with: its own
// picture (reduced to an original-style 113-colour world) or a world of
// another installed game. Results are cached; the base game's own worlds
// need nothing.
class LookResolver {
public:
    explicit LookResolver(const skyroads::GameLibrary& library) : library_(library) {}

    // nullopt: the map uses one of the base game's own worlds.
    std::optional<skyroads::PictureArchive> picture(const skyroads::Pack& pack, const skyroads::PackMap& map) {
        const skyroads::PackLook& look = map.look;
        const std::size_t world = std::size_t(std::clamp(look.world, 0, skyroads::kPackWorlds - 1));
        if (!look.image.empty()) {
            const auto file = pack.files.find(look.image);
            if (file == pack.files.end()) return std::nullopt;
            const std::string key = pack.details.id + "/" + look.image + "/" +
                                    std::to_string(file->second.size()) + "/" +
                                    std::to_string(skyroads::crc32(file->second));
            auto it = pictures_.find(key);
            if (it == pictures_.end()) {
                it = pictures_.emplace(key, skyroads::world_from_image(skyroads::decode_png(file->second))).first;
            }
            return it->second;
        }
        if (!look.game.empty() && look.game != pack.details.base_edition) {
            for (const auto& e : library_.entries()) {
                if (e.pack || !e.report.playable() || !e.report.profile || e.report.profile->id != look.game) continue;
                auto& res = games_[e.id];
                if (!res) {
                    skyroads::ProviderAssetReader reader(e.provider);
                    res = std::make_unique<skyroads::ProductResources>(skyroads::ProductResources::load(reader));
                }
                return res->visuals().world(world);
            }
        }
        return std::nullopt;
    }

    // The art a map is drawn with: the base art, with the map's world
    // replaced when its look needs it (null: the base art as it is).
    std::shared_ptr<const skyroads::GameplayVisualAssets> visuals(const skyroads::GameplayVisualAssets& base,
                                                                  const skyroads::Pack& pack,
                                                                  const skyroads::PackMap& map) {
        auto pic = picture(pack, map);
        if (!pic) return nullptr;
        return std::make_shared<const skyroads::GameplayVisualAssets>(
            base.with_world(std::size_t(std::clamp(map.look.world, 0, skyroads::kPackWorlds - 1)), std::move(*pic)));
    }

    // Every map's picture, by map id (for a game session).
    std::map<std::string, skyroads::PictureArchive> pictures(const skyroads::Pack& pack) {
        std::map<std::string, skyroads::PictureArchive> out;
        for (const auto& m : pack.maps) {
            try {
                if (auto p = picture(pack, m)) out.emplace(m.id, std::move(*p));
            } catch (const std::exception& error) {
                SDL_Log("background of %s: %s", m.name.c_str(), error.what());
            }
        }
        return out;
    }

private:
    const skyroads::GameLibrary& library_;
    std::map<std::string, skyroads::PictureArchive> pictures_;
    std::map<std::string, std::unique_ptr<skyroads::ProductResources>> games_;
};

// The pictures the background chooser shows, by key: "world:<edition>:<w>"
// for a world of an installed game, "own:<pack id>:<map id>" for a map's own
// picture (as it will look: reduced to an original-style world). Cached.
class BackgroundPictures {
public:
    explicit BackgroundPictures(const skyroads::GameLibrary& library) : library_(library) {}

    // A pack whose pictures are looked up first (the editor's, which may be
    // newer than the library's copy).
    void set_pack(const skyroads::Pack* pack) { pack_ = pack; }
    void forget(const std::string& key) { cache_.erase(key); }

    skyroads::PictureRef get(const std::string& key) {
        auto it = cache_.find(key);
        if (it == cache_.end()) {
            skyroads::RgbaImage image;
            try {
                image = make(key);
            } catch (const std::exception& error) {
                SDL_Log("picture %s: %s", key.c_str(), error.what());
            }
            it = cache_.emplace(key, std::move(image)).first;
        }
        if (it->second.pixels.empty()) return {};
        return {&it->second.pixels, it->second.width, it->second.height};
    }

    static skyroads::RgbaImage to_rgba(const skyroads::PictureArchive& world) {
        skyroads::RgbaImage out;
        const auto& pic = world.pictures.front();
        out.width = pic.line_length;
        out.height = pic.lines;
        out.pixels.resize(std::size_t(out.width) * std::size_t(out.height) * 4);
        for (std::size_t i = 0; i < pic.pixels.size(); ++i) {
            const std::uint8_t local = pic.pixels[i];
            const auto c = local < world.palette.size() ? world.palette[local] : skyroads::PicturePaletteColor{};
            std::uint8_t* o = &out.pixels[i * 4];
            o[0] = std::uint8_t(local ? c.red * 255 / 63 : 0);
            o[1] = std::uint8_t(local ? c.green * 255 / 63 : 0);
            o[2] = std::uint8_t(local ? c.blue * 255 / 63 : 0);
            o[3] = 255;
        }
        return out;
    }

private:
    skyroads::RgbaImage make(const std::string& key) {
        const auto a = key.find(':');
        const auto b = key.rfind(':');
        if (a == std::string::npos || b == a) return {};
        const std::string kind = key.substr(0, a);
        const std::string first = key.substr(a + 1, b - a - 1);
        const std::string last = key.substr(b + 1);
        if (kind == "world") {
            const int world = std::clamp(std::atoi(last.c_str()), 0, skyroads::kPackWorlds - 1);
            for (const auto& e : library_.entries()) {
                if (e.pack || !e.report.playable() || !e.report.profile || e.report.profile->id != first) continue;
                auto& res = games_[e.id];
                if (!res) {
                    skyroads::ProviderAssetReader reader(e.provider);
                    res = std::make_unique<skyroads::ProductResources>(skyroads::ProductResources::load(reader));
                }
                return to_rgba(res->visuals().world(std::size_t(world)));
            }
            return {};
        }
        if (kind == "own") {
            const skyroads::Pack* pack = pack_ && pack_->details.id == first ? pack_ : nullptr;
            if (pack == nullptr) {
                const skyroads::LibraryEntry* e = library_.find(first);
                if (e && e->pack_data) pack = e->pack_data.get();
            }
            const skyroads::PackMap* map = pack ? pack->find_map(last) : nullptr;
            if (map == nullptr || map->look.image.empty()) return {};
            const auto file = pack->files.find(map->look.image);
            if (file == pack->files.end()) return {};
            return to_rgba(skyroads::world_from_image(skyroads::decode_png(file->second)));
        }
        return {};
    }

    const skyroads::GameLibrary& library_;
    const skyroads::Pack* pack_ = nullptr;
    std::map<std::string, skyroads::RgbaImage> cache_;
    std::map<std::string, std::unique_ptr<skyroads::ProductResources>> games_;
};

// Live enhanced 3D view of a road in a canvas rectangle: the editor preview
// and the launcher road preview. World picture without the dashboard,
// filled to the frame; widescreen projection through the recovered lens.
// Without a run it is a slow fly-through; with one (set_replay) it plays
// the run back tick by tick, ship included, and loops.
class RoadPreview {
public:
    void set_level(const skyroads::ProductResources& resources,
                   std::size_t playable_level,
                   const skyroads::DecodedRoadLevel& level,
                   std::shared_ptr<const skyroads::GameplayVisualAssets> visuals = nullptr) {
        visuals_ = std::move(visuals);
        const skyroads::GameplayVisualAssets& art = visuals_ ? *visuals_ : resources.visuals();
        geometry_ = skyroads::DecodedLevelGeometry::decode(level, playable_level);
        mesh_ = skyroads::build_product_scene_mesh(geometry_);
        const std::size_t world = playable_level / 3u;
        palette_ = art.palette(level.palette, world);
        builder_ = std::make_unique<skyroads::GameplaySceneBuilder>(
            geometry_, palette_, skyroads::product_gameplay_config(level, true));
        layers_ = std::make_unique<skyroads::ProductEnhancedRasterLayers>();
        layers_->background = art.world_frame(world);
        layers_->background_fill = true;
        rows_ = level.rows.size();
        resources_ = &resources;
        playable_level_ = playable_level;
        level_ = level;
        replay_.reset();
    }

    // Plays `run` instead of the fly-through (it must reproduce on this
    // road: RunLibrary::showcase checks that).
    void set_replay(std::optional<skyroads::RunRecord> run) {
        replay_ = std::move(run);
        stepper_.reset();
    }

    bool ready() const { return mesh_ != nullptr; }
    bool replaying() const { return replay_.has_value(); }
    const std::optional<skyroads::RunRecord>& replay() const { return replay_; }
    std::size_t rows() const { return rows_; }

    // The road seen from a camera row (fractional; the lens is fixed on the
    // road's centre), with an optional overlay: 3D editing.
    void present_view(ProductPlatform& platform, const skyroads::UiCanvas& canvas, skyroads::UiRect r,
                      double row, const skyroads::UiCanvas* overlay) const {
        skyroads::GameplayState state;
        state.position.x = static_cast<std::uint32_t>(std::max(0.0, row) * 65536.0);
        state.position.y = static_cast<std::uint16_t>(
            skyroads::kCrossOrigin * skyroads::kCrossUnit + 3.5 * skyroads::kCrossPerLane * skyroads::kCrossUnit);
        state.position.z = skyroads::kGameplayGround;
        const skyroads::GameplayScene scene = builder_->build(state, skyroads::GameplayPersistent{}, 0);
        present_scenes(platform, canvas, r, mesh_, scene, scene, 1.0, *layers_, overlay);
    }

    // Fly-through: `row` in road rows (fractional), `lane` in 0..7 lanes
    // (3.5 = centre).
    void present(ProductPlatform& platform, const skyroads::UiCanvas& canvas,
                 skyroads::UiRect r, double row, double lane) const {
        skyroads::GameplayState state;
        state.position.x = static_cast<std::uint32_t>(std::max(0.0, row) * 65536.0);
        state.position.y = static_cast<std::uint16_t>(
            skyroads::kCrossOrigin * skyroads::kCrossUnit +
            std::clamp(lane, 0.0, 7.0) * skyroads::kCrossPerLane * skyroads::kCrossUnit);
        state.position.z = skyroads::kGameplayGround;
        const skyroads::GameplayScene scene =
            builder_->build(state, skyroads::GameplayPersistent{}, 0);
        present_scenes(platform, canvas, r, mesh_, scene, scene, 1.0, *layers_);
    }

    // Replay: `seconds` since the preview started. One game tick per
    // 1/36 s as in the game, the last frame held briefly, then it loops.
    void present_replay(ProductPlatform& platform, const skyroads::UiCanvas& canvas,
                        skyroads::UiRect r, double seconds) {
        const std::uint64_t ticks = replay_->ticks.size();
        const std::uint64_t hold = std::uint64_t(1.5 * skyroads::kGameTicksPerSecond);
        const double at = std::max(0.0, seconds) * skyroads::kGameTicksPerSecond;
        const std::uint64_t cycle = std::uint64_t(at) % (ticks + hold);
        if (!stepper_ || cycle < shown_) restart_replay();
        while (shown_ < std::min(cycle, ticks)) {
            const skyroads::RunTick& tick = replay_->ticks[shown_++];
            stepper_->step(skyroads::unpack_controls(tick.controls), tick.clock);
            show_state();
        }
        const double alpha = cycle < ticks ? at - std::floor(at) : 1.0;
        present_scenes(platform, canvas, r, picture_.mesh(), picture_.previous_scene(),
                       picture_.current_scene(), alpha, picture_.layers());
    }

private:
    void restart_replay() {
        const std::size_t world = playable_level_ / 3u;
        picture_.begin_level(playable_level_, world, level_, resources_->trek(),
                             visuals_ ? *visuals_ : resources_->visuals(), palette_);
        stepper_.emplace(level_, replay_->adjust_jumps);
        shown_ = 0;
        show_state();
    }

    void show_state() {
        const bool sticky = stepper_->persistent().sticky != 0;
        const skyroads::FaithfulFrameResult frame = picture_.render_state(stepper_->state(), sticky);
        picture_.update_enhanced(stepper_->state(), frame, sticky, 0);
        // World and ship only: no dashboard over the preview.
        skyroads::ProductEnhancedRasterLayers& layers = picture_.layers();
        layers.foreground.fill(0);
        layers.cockpit_mask.fill(0);
        layers.wide_cockpit = nullptr;
        layers.background_fill = true;
    }

    void present_scenes(ProductPlatform& platform, const skyroads::UiCanvas& canvas,
                        skyroads::UiRect r,
                        const std::shared_ptr<const skyroads::ProductSceneMesh>& mesh,
                        const skyroads::GameplayScene& previous,
                        const skyroads::GameplayScene& current, double alpha,
                        const skyroads::ProductEnhancedRasterLayers& layers,
                        const skyroads::UiCanvas* overlay = nullptr) const {
        int w = 0;
        int h = 0;
        platform.window_pixel_size(w, h);
        const float sx = float(w) / float(canvas.width());
        const float sy = float(h) / float(canvas.height());
        platform.present_canvas_with_preview(
            canvas.pixels(), canvas.width(), canvas.height(),
            int(r.x * sx), int(h - (r.y + r.h) * sy), int(r.w * sx), int(r.h * sy),
            mesh, previous, current, alpha, layers, overlay);
    }

    std::shared_ptr<const skyroads::DecodedLevelGeometry> geometry_;
    std::shared_ptr<const skyroads::ProductSceneMesh> mesh_;
    std::unique_ptr<skyroads::GameplaySceneBuilder> builder_;
    std::unique_ptr<skyroads::ProductEnhancedRasterLayers> layers_;
    skyroads::GameplayPalette palette_{};
    std::size_t rows_ = 0;
    const skyroads::ProductResources* resources_ = nullptr;
    std::shared_ptr<const skyroads::GameplayVisualAssets> visuals_;
    std::size_t playable_level_ = 0;
    skyroads::DecodedRoadLevel level_{};
    std::optional<skyroads::RunRecord> replay_;
    std::optional<skyroads::GameplayStepper> stepper_;
    skyroads::GameplayPicture picture_;
    std::uint64_t shown_ = 0;  // ticks stepped
};

// Integrated track editor session: edits the roads of one library entry
// (an original distribution or a campaign) without touching its files.
class EditorSession {
public:
    EditorSession(const ProductOptions& options,
                  ProductPlatform& platform,
                  skyroads::ProductRuntimeSettings& settings,
                  SessionHooks& hooks,
                  skyroads::UserDataStore& store,
                  skyroads::GameLibrary& library,
                  const skyroads::LibraryEntry& entry,
                  std::size_t map_index)
        : options_(options), platform_(platform), settings_(settings),
          hooks_(hooks), store_(store), library_(library),
          entry_(entry) {
        if (!entry.own_pack()) throw std::runtime_error("only your own packs can be edited");
        if (!entry.provider) throw std::runtime_error("the pack's base game is missing");
        folder_ = entry.pack_folder;
        pack_ = skyroads::Pack::load(folder_);
        if (pack_.maps.empty()) throw std::runtime_error("the pack has no maps");
        base_provider_ = entry.provider;
        skyroads::ProviderAssetReader reader(base_provider_);
        resources_ = std::make_unique<skyroads::ProductResources>(
            skyroads::ProductResources::load(reader));
        open_map(std::min(map_index, pack_.maps.size() - 1));
    }

    // The map shown when the editor closed (0-based).
    std::size_t current_map() const { return index_; }

    // Returns false if the application should quit.
    bool run() {
        platform_.set_ui_capture(true);
        const std::uint64_t start = SDL_GetTicksNS();
        while (true) {
            platform_.pump_events();
            if (platform_.quitting()) return false;
            for (const auto& event : platform_.take_ui_events()) {
                if (!dispatch(event)) {
                    platform_.set_text_input(false);
                    return !platform_.quitting();
                }
            }
            for (std::size_t a = 0;
                 a < static_cast<std::size_t>(skyroads::ProductAction::Count); ++a) {
                (void)platform_.input().consume_pressed(
                    static_cast<skyroads::ProductAction>(a));
            }
            while (auto choice = platform_.take_file_choice()) picture_chosen(*choice);
            draw((SDL_GetTicksNS() - start) / 1e9);
            if (!options_.capture_frame.empty() && platform_.capture_written()) return false;
            SDL_Delay(16);
        }
    }

private:
    void open_map(std::size_t index) {
        if (view_) stash_current();
        index_ = std::min(index, pack_.maps.size() - 1);
        const auto it = edited_.find(index_);
        skyroads::EditorDocument document(it != edited_.end() ? it->second.road : pack_.maps[index_].road);
        if (it != edited_.end()) document = std::move(it->second.document);
        edited_.erase(index_);
        for (const auto& e : library_.entries()) {
            if (!e.source.empty() && !e.own_pack()) document.protect_path(e.source);
        }
        if (!view_) {
            view_ = std::make_unique<skyroads::EditorView>(std::move(document));
            view_->set_preview_active(true);
        } else {
            view_->set_document(std::move(document));
        }
        show_title();
        view_->set_background_label(background_label());
        mesh_revision_ = ~std::uint64_t(0);
    }

    void show_title() {
        const std::string title = pack_.details.name + " - " + pack_.maps[index_].name;
        view_->set_title(title + "  (" + std::to_string(index_ + 1) + " of " +
                         std::to_string(pack_.maps.size()) + ")");
        platform_.set_window_title(title + " - SkyRoads Definitive");
    }

    // Keeps the open map's unsaved edits (and undo history) while another
    // map is shown.
    void stash_current() {
        if (view_ && view_->document().dirty()) {
            edited_[index_] = {view_->document().road(), view_->document()};
        }
    }

    bool dirty() const {
        return view_->document().dirty() || !edited_.empty();
    }

    // The map's background in words, for the level panel.
    std::string background_label() const {
        const skyroads::PackLook& look = pack_.maps[index_].look;
        if (!look.image.empty()) return "own picture";
        std::string label = "world " + std::to_string(look.world + 1);
        if (!look.game.empty() && look.game != pack_.details.base_edition) {
            for (const auto& e : library_.entries()) {
                if (!e.pack && e.report.profile && e.report.profile->id == look.game) {
                    label += ", " + e.subtitle;
                    break;
                }
            }
        }
        return label;
    }

    void open_background_chooser() {
        std::vector<skyroads::BackgroundGame> others;
        std::set<std::string> seen{pack_.details.base_edition};
        for (const auto& e : library_.entries()) {
            if (e.pack || !e.report.playable() || !e.report.profile) continue;
            if (!seen.insert(e.report.profile->id).second) continue;
            others.push_back({e.report.profile->id, e.subtitle});
        }
        const skyroads::PackMap& map = pack_.maps[index_];
        pictures_.set_pack(&pack_);
        chooser_.open(map.name, pack_.details.base_edition, std::move(others), map.look.world, map.look.game,
                      !map.look.image.empty(), "own:" + pack_.details.id + ":" + map.id);
    }

    // Applies a background choice to the open map and stores it in the
    // pack at once (only the pack's settings: unsaved road edits stay
    // unsaved).
    void background_chosen(const skyroads::BackgroundChoice& choice) {
        using K = skyroads::BackgroundChoice::Kind;
        if (choice.kind == K::OwnPicture) {
            platform_.ask_open_file("bg:" + pack_.maps[index_].id, "PNG picture", "png");
            return;
        }
        if (choice.kind != K::World) return;
        skyroads::PackLook& look = pack_.maps[index_].look;
        if (!look.image.empty()) pack_.files.erase(look.image);
        look.image.clear();
        look.world = std::clamp(choice.world, 0, skyroads::kPackWorlds - 1);
        look.game = choice.edition == pack_.details.base_edition ? std::string() : choice.edition;
        store_background();
    }

    void picture_chosen(const ProductPlatform::FileChoice& choice) {
        if (choice.path.empty() || choice.tag.rfind("bg:", 0) != 0) return;
        const std::string map_id = choice.tag.substr(3);
        try {
            std::ifstream in(std::filesystem::u8path(choice.path), std::ios::binary);
            std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
            (void)skyroads::world_from_image(skyroads::decode_png(bytes));  // must work as a background
            for (auto& m : pack_.maps) {
                if (m.id != map_id) continue;
                const std::string name = m.id + "BG.PNG";
                pack_.files[name] = std::move(bytes);
                m.look.image = name;
                pictures_.forget("own:" + pack_.details.id + ":" + m.id);
                break;
            }
            store_background();
        } catch (const std::exception& error) {
            SDL_Log("background picture: %s", error.what());
            view_->set_status("That picture couldn't be used.", true);
        }
    }

    void store_background() {
        // Only the manifest and pictures change; the map files on disk keep
        // their saved roads (edits in the editor stay unsaved).
        pack_.save(folder_);
        view_->set_background_label(background_label());
        mesh_revision_ = ~std::uint64_t(0);
        view_->set_status("Background set");
    }

    // Writes the open map (and any other edited map) into the pack.
    void save_all() {
        stash_current();
        // A name typed in the editor renames the map in its pack.
        auto take = [&](std::size_t i, const skyroads::EditorDocument& document) {
            pack_.maps[i].road = document.road();
            if (!document.road().name.empty()) pack_.maps[i].name = document.road().name;
            pack_.maps[i].road.name = pack_.maps[i].name;
            pack_.save_map(folder_, i);
        };
        for (auto& [i, e] : edited_) take(i, e.document);
        edited_.clear();
        take(index_, view_->document());
        view_->document().mark_clean();
        show_title();
        view_->set_status("Saved to " + pack_.details.name);
    }

    static skyroads::EditorInput::Key map_key(int scancode, char& ch) {
        using K = skyroads::EditorInput::Key;
        ch = 0;
        switch (scancode) {
        case SDL_SCANCODE_UP: return K::Up;
        case SDL_SCANCODE_DOWN: return K::Down;
        case SDL_SCANCODE_LEFT: return K::Left;
        case SDL_SCANCODE_RIGHT: return K::Right;
        case SDL_SCANCODE_PAGEUP: return K::PageUp;
        case SDL_SCANCODE_PAGEDOWN: return K::PageDown;
        case SDL_SCANCODE_HOME: return K::Home;
        case SDL_SCANCODE_END: return K::End;
        case SDL_SCANCODE_INSERT: return K::Insert;
        case SDL_SCANCODE_DELETE: return K::Delete;
        case SDL_SCANCODE_BACKSPACE: return K::Backspace;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER: return K::Enter;
        case SDL_SCANCODE_ESCAPE: return K::Escape;
        case SDL_SCANCODE_TAB: return K::Tab;
        default: break;
        }
        if (scancode >= SDL_SCANCODE_F1 && scancode <= SDL_SCANCODE_F12) {
            return static_cast<K>(static_cast<int>(K::F1) + (scancode - SDL_SCANCODE_F1));
        }
        const SDL_Keycode key = SDL_GetKeyFromScancode(
            static_cast<SDL_Scancode>(scancode), SDL_KMOD_NONE, false);
        if (key >= 32 && key < 127) {
            ch = static_cast<char>(key);
            return K::Char;
        }
        return K::None;
    }

    float to_canvas(float points) const { return points * density_ / canvas_scale_; }

    bool dispatch(const UiEvent& e) {
        if (chooser_.active()) {
            using G = skyroads::GridInput::Kind;
            skyroads::GridInput g{G::Motion, to_canvas(e.x), to_canvas(e.y)};
            switch (e.kind) {
            case UiEvent::Kind::Key:
                switch (e.code) {
                case SDL_SCANCODE_UP: g.kind = G::Up; break;
                case SDL_SCANCODE_DOWN: g.kind = G::Down; break;
                case SDL_SCANCODE_LEFT: g.kind = G::Left; break;
                case SDL_SCANCODE_RIGHT: g.kind = G::Right; break;
                case SDL_SCANCODE_RETURN:
                case SDL_SCANCODE_KP_ENTER:
                case SDL_SCANCODE_SPACE: g.kind = G::Confirm; break;
                case SDL_SCANCODE_ESCAPE:
                case SDL_SCANCODE_BACKSPACE: g.kind = G::Back; break;
                default: return true;
                }
                break;
            case UiEvent::Kind::Click:
                g.kind = e.code == SDL_BUTTON_RIGHT ? G::Back : G::Click;
                break;
            case UiEvent::Kind::Motion: break;
            case UiEvent::Kind::Wheel:
                g.kind = G::Wheel;
                g.y = e.y;
                break;
            default: return true;
            }
            background_chosen(chooser_.handle(g));
            return true;
        }
        skyroads::EditorInput in;
        const SDL_Keymod mods = SDL_GetModState();
        in.shift = (mods & SDL_KMOD_SHIFT) != 0;
        in.ctrl = (mods & SDL_KMOD_CTRL) != 0;
        in.alt = (mods & SDL_KMOD_ALT) != 0;
        switch (e.kind) {
        case UiEvent::Kind::Key: {
            // Previous/next map of the pack: Alt+PageUp/PageDown.
            if (in.alt && (e.code == SDL_SCANCODE_PAGEUP || e.code == SDL_SCANCODE_PAGEDOWN)) {
                if (e.code == SDL_SCANCODE_PAGEDOWN && index_ + 1 < pack_.maps.size()) open_map(index_ + 1);
                if (e.code == SDL_SCANCODE_PAGEUP && index_ > 0) open_map(index_ - 1);
                return true;
            }
            char ch = 0;
            in.kind = skyroads::EditorInput::Kind::Key;
            in.key = map_key(e.code, ch);
            in.ch = ch;
            if (in.key == skyroads::EditorInput::Key::None) return true;
            break;
        }
        case UiEvent::Kind::Text:
            in.kind = skyroads::EditorInput::Kind::Text;
            in.text = e.text;
            break;
        case UiEvent::Kind::Click:
            in = skyroads::EditorInput::pointer(skyroads::EditorInput::Kind::PointerDown,
                                                to_canvas(e.x), to_canvas(e.y), e.code);
            break;
        case UiEvent::Kind::Release:
            in = skyroads::EditorInput::pointer(skyroads::EditorInput::Kind::PointerUp,
                                                to_canvas(e.x), to_canvas(e.y), e.code);
            break;
        case UiEvent::Kind::Motion:
            in = skyroads::EditorInput::pointer(skyroads::EditorInput::Kind::PointerMotion,
                                                to_canvas(e.x), to_canvas(e.y), e.code);
            break;
        case UiEvent::Kind::Wheel:
            in.kind = skyroads::EditorInput::Kind::Wheel;
            in.wheel_x = e.x;
            in.wheel_y = e.y;
            in.x = last_pointer_x_;
            in.y = last_pointer_y_;
            break;
        case UiEvent::Kind::DropFile:
            return true;
        }
        if (in.kind == skyroads::EditorInput::Kind::PointerMotion) {
            last_pointer_x_ = in.x;
            last_pointer_y_ = in.y;
        }
        const skyroads::EditorCommand command = view_->handle(in);
        // A name or value field takes typed text only while it is open.
        if (view_->text_editing() != text_input_) {
            text_input_ = view_->text_editing();
            platform_.set_text_input(text_input_);
        }
        return perform(command);
    }

    bool perform(const skyroads::EditorCommand& command) {
        using C = skyroads::EditorCommand::Kind;
        try {
            switch (command.kind) {
            case C::None: return true;
            case C::Quit: {
                if (!dirty()) return false;
                skyroads::MenuView menu;
                menu.set_title("UNSAVED CHANGES");
                menu.set_subtitle(pack_.details.name);
                menu.set_actions({"Save", "Discard", "Cancel"});
                const int choice = platform_.run_menu(menu, false);
                platform_.set_ui_capture(true);
                if (choice == 0) {
                    save_all();
                    return false;
                }
                return choice != 1;  // Discard leaves; Cancel stays
            }
            case C::Preview3D:
                view_->set_preview_active(!view_->preview_active());
                return true;
            case C::Save:
                save_all();
                return true;
            case C::Background:
                open_background_chooser();
                return true;
            case C::Playtest:
                playtest(command.row);
                return !platform_.quitting();
            }
        } catch (const std::exception& error) {
            view_->set_status(error.what(), true);
        }
        return true;
    }

    // Plays the map as it is now (saved or not), from a row.
    void playtest(std::size_t from_row) {
        // The ship starts on row 3; a playtest from row R plays the road
        // from R-3 on, so the first controllable row is R.
        skyroads::RoadDocument road = view_->document().road();
        const std::size_t first = from_row > 3 ? from_row - 3 : 0;
        if (first > 0 && first < road.rows.size()) {
            road.rows.erase(road.rows.begin(), road.rows.begin() + std::ptrdiff_t(first));
        }
        auto test = std::make_shared<skyroads::Pack>(skyroads::Pack::create("Playtest"));
        test->add_map(std::move(road), pack_.maps[index_].name, pack_.maps[index_].look);
        std::map<std::string, skyroads::PictureArchive> pictures;
        if (auto picture = looks_.picture(pack_, pack_.maps[index_])) {
            pictures.emplace(test->maps.front().id, std::move(*picture));
        }
        LaunchTarget target{base_provider_, store_.root() / "editor" / "playtest", "Playtest", nullptr, {}};
        std::filesystem::create_directories(target.data_dir);
        ProductOptions options = options_;
        options.pack = test;
        options.pack_pictures = std::move(pictures);
        options.start_road = 1;
        options.playtest = true;
        options.capture_frame.clear();
        platform_.set_ui_capture(false);
        run_game_session(options, platform_, settings_, hooks_, store_.root(), target);
        platform_.set_ui_capture(true);
        platform_.set_window_title(pack_.details.name + " - " + pack_.maps[index_].name + " - SkyRoads Definitive");
        view_->set_status("Playtest finished (from row " + std::to_string(from_row) + ")");
    }

    void update_preview(bool needed = false) {
        if (!view_->preview_active() && !needed) return;
        const auto& document = view_->document();
        if (mesh_revision_ != document.revision() || !preview_.ready()) {
            const skyroads::RoadDocument& road = document.road();
            skyroads::DecodedRoadLevel level;
            level.archive_index = index_ + 1;
            level.config = road.config;
            level.palette = road.palette;
            level.rows = road.rows;
            std::shared_ptr<const skyroads::GameplayVisualAssets> art;
            try {
                art = looks_.visuals(resources_->visuals(), pack_, pack_.maps[index_]);
            } catch (const std::exception& error) {
                SDL_Log("background of %s: %s", pack_.maps[index_].name.c_str(), error.what());
            }
            preview_.set_level(*resources_, pack_scene_tag(pack_.maps[index_].look.world), level, art);
            mesh_revision_ = document.revision();
        }
    }

    void draw(double t) {
        int w = 0;
        int h = 0;
        platform_.window_pixel_size(w, h);
        density_ = platform_.window_pixel_density();
        canvas_scale_ = w > 2400 ? 2.0f : 1.0f;
        const int cw = std::max(640, int(w / canvas_scale_));
        const int ch = std::max(400, int(h / canvas_scale_));
        if (canvas_.width() != cw || canvas_.height() != ch) {
            canvas_.resize(cw, ch);
            view_->layout(cw, ch);
        }
        view_->draw(canvas_, t);
        if (chooser_.active()) {
            // The 3D preview is composited over the canvas: it pauses while
            // the chooser is open over it.
            chooser_.draw(canvas_, {0, 0, cw, ch}, t,
                          [this](const std::string& key) { return pictures_.get(key); });
            platform_.present_canvas(canvas_.pixels(), cw, ch);
            return;
        }
        view_->set_pixel_aspect_vga(settings_.pixel_aspect == skyroads::ProductPixelAspect::VgaCorrected4x3);
        if (view_->view3d()) {
            // 3D editing: the road through the game's own renderer fills the
            // editing area, with the cursor, selection and hover outlined.
            update_preview(true);
            const skyroads::UiRect r = view_->view3d_rect();
            if (preview_.ready() && r.w > 0 && r.h > 0) {
                if (overlay_.width() != r.w || overlay_.height() != r.h) overlay_.resize(r.w, r.h);
                view_->draw_overlay3d(overlay_, t);
                preview_.present_view(platform_, canvas_, r, view_->camera_row(), &overlay_);
                return;
            }
        }
        update_preview();
        if (view_->preview_active() && preview_.ready()) {
            preview_.present(platform_, canvas_, view_->preview_rect(),
                             double(view_->focus_row()), view_->focus_lane() * 7.0);
        } else {
            platform_.present_canvas(canvas_.pixels(), cw, ch);
        }
    }

    struct Edited {
        skyroads::RoadDocument road;
        skyroads::EditorDocument document;
    };

    const ProductOptions& options_;
    ProductPlatform& platform_;
    skyroads::ProductRuntimeSettings& settings_;
    SessionHooks& hooks_;
    skyroads::UserDataStore& store_;
    skyroads::GameLibrary& library_;
    const skyroads::LibraryEntry& entry_;
    std::filesystem::path folder_;
    skyroads::Pack pack_;
    std::shared_ptr<const skyroads::AssetProvider> base_provider_;
    std::unique_ptr<skyroads::ProductResources> resources_;
    std::map<std::size_t, Edited> edited_;
    LookResolver looks_{library_};
    BackgroundPictures pictures_{library_};
    skyroads::BackgroundChooser chooser_;
    skyroads::UiCanvas overlay_;
    std::unique_ptr<skyroads::EditorView> view_;
    std::size_t index_ = 0;
    bool text_input_ = false;
    skyroads::UiCanvas canvas_;
    float density_ = 1.0f;
    float canvas_scale_ = 1.0f;
    float last_pointer_x_ = 0;
    float last_pointer_y_ = 0;
    std::uint64_t mesh_revision_ = ~std::uint64_t(0);
    RoadPreview preview_;
};

std::vector<std::filesystem::path> default_library_roots(
    const ProductOptions& options,
    const std::filesystem::path& user_root) {
    std::vector<std::filesystem::path> roots;
    auto add = [&](const std::filesystem::path& p) {
        std::error_code ec;
        const auto canonical = std::filesystem::weakly_canonical(p, ec);
        const auto key = ec ? p : canonical;
        for (const auto& r : roots) {
            if (r == key) return;
        }
        roots.push_back(key);
    };
    for (const auto& dir : options.library_dirs) add(dir);
    if (!options.library_dirs.empty()) return roots;
    if (const char* base = SDL_GetBasePath()) {
        add(std::filesystem::path(base) / "games");
    }
    add(std::filesystem::current_path() / "games");
#if defined(__ANDROID__)
    // App-specific external storage is user-reachable over USB/file managers
    // without extra permissions: Android/data/<app id>/files/games.
    if (const char* external = SDL_GetAndroidExternalStoragePath()) {
        std::error_code ec_android;
        std::filesystem::create_directories(
            std::filesystem::path(external) / "games", ec_android);
        add(std::filesystem::path(external) / "games");
    }
#endif
    const auto user_games = user_root / "games";
    std::error_code ec;
    std::filesystem::create_directories(user_games, ec);
    add(user_games);
    return roots;
}

class Launcher {
public:
    Launcher(const ProductOptions& options,
             ProductPlatform& platform,
             skyroads::ProductRuntimeSettings& settings,
             SessionHooks& hooks,
             skyroads::UserDataStore& store,
             skyroads::GameLibrary& library)
        : options_(options), platform_(platform), settings_(settings),
          hooks_(hooks), store_(store), library_(library) {}

    int run() {
        refresh();
        view_.set_picture_source([this](const std::string& key) { return pictures_.get(key); });
        view_.set_library_roots([&] {
            std::vector<std::string> r;
            for (const auto& p : library_.roots()) r.push_back(p.string());
            return r;
        }());
        const std::uint64_t start = SDL_GetTicksNS();
        platform_.set_ui_capture(true);
        while (true) {
            platform_.pump_events();
            if (platform_.quitting()) return 0;
            for (const auto& event : platform_.take_ui_events()) {
                if (!dispatch(translate(event))) return 0;
            }
            using A = skyroads::ProductAction;
            using K = skyroads::LauncherInput::Kind;
            const std::pair<A, K> semantic[] = {
                {A::Up, K::Up}, {A::Down, K::Down}, {A::Left, K::Left},
                {A::Right, K::Right}, {A::Confirm, K::Confirm},
                {A::Back, K::Back}, {A::Jump, K::Mark}, {A::Menu, K::Context}};
            while (auto choice = platform_.take_file_choice()) file_chosen(*choice);
            for (const auto& [action, kind] : semantic) {
                if (platform_.input().consume_pressed(action)) {
                    if (view_.filter_editing() &&
                        kind != K::Confirm && kind != K::Back) {
                        continue;
                    }
                    if (!dispatch({kind, -1, -1})) return 0;
                }
            }
            // Start (gamepad) / F1 opens the settings, as S does.
            if (platform_.input().consume_pressed(A::Overlay) && !view_.filter_editing()) {
                if (!dispatch({K::Settings, -1, -1})) return 0;
            }
            draw((SDL_GetTicksNS() - start) / 1e9);
            if (!options_.capture_frame.empty() && platform_.capture_written()) {
                // The platform has captured the presented framebuffer
                // (canvas plus any GPU preview), after --capture-after.
                return 0;
            }
            SDL_Delay(16);
        }
    }

private:
    skyroads::LauncherInput translate(const UiEvent& e) const {
        using K = skyroads::LauncherInput::Kind;
        const float d = canvas_scale_;
        switch (e.kind) {
        case UiEvent::Kind::Click:
            return {e.code == SDL_BUTTON_RIGHT ? K::Context
                    : e.clicks >= 2 ? K::DoubleClick : K::Click,
                    e.x * density_ / d, e.y * density_ / d, {}};
        case UiEvent::Kind::Release:
        case UiEvent::Kind::Motion:
            return {K::Motion, e.x * density_ / d, e.y * density_ / d, {}};
        case UiEvent::Kind::Wheel:
            return {K::Wheel, 0, e.y, {}};
        case UiEvent::Kind::Text:
            return {K::Text, 0, 0, e.text};
        case UiEvent::Kind::DropFile:
            return {K::Drop, 0, 0, e.text};
        case UiEvent::Kind::Key:
            switch (e.code) {
            case SDL_SCANCODE_F5: return {K::Refresh};
            case SDL_SCANCODE_TAB: return {K::CycleSort};
            case SDL_SCANCODE_SLASH:
            case SDL_SCANCODE_F3: return {K::ToggleFilterEditing};
            case SDL_SCANCODE_BACKSPACE: return {K::Backspace};
            case SDL_SCANCODE_PAGEUP: return {K::PageUp};
            case SDL_SCANCODE_PAGEDOWN: return {K::PageDown};
            case SDL_SCANCODE_HOME: return {K::Home};
            case SDL_SCANCODE_END: return {K::End};
            case SDL_SCANCODE_E:
                return view_.filter_editing() ? skyroads::LauncherInput{K::Motion, -1, -1, {}}
                                              : skyroads::LauncherInput{K::Editor};
            case SDL_SCANCODE_S:
            case SDL_SCANCODE_F1:
                return view_.filter_editing() ? skyroads::LauncherInput{K::Motion, -1, -1, {}}
                                              : skyroads::LauncherInput{K::Settings};
            case SDL_SCANCODE_R:
            case SDL_SCANCODE_N:
            case SDL_SCANCODE_C:
            case SDL_SCANCODE_M:
            case SDL_SCANCODE_P:
            case SDL_SCANCODE_DELETE: {
                if (view_.filter_editing()) return {K::Motion, -1, -1, {}};
                switch (e.code) {
                case SDL_SCANCODE_R: return {K::Watch};
                case SDL_SCANCODE_N: return {K::NewMap};
                case SDL_SCANCODE_C: return {K::CopyIn};
                case SDL_SCANCODE_M: return {K::MapMenu};
                case SDL_SCANCODE_P: return {K::PackMenu};
                default: return {K::Delete};
                }
            }
            default: break;
            }
            break;
        }
        return {K::Motion, -1, -1, {}};
    }

    // Returns false when the launcher should exit.
    bool dispatch(const skyroads::LauncherInput& input) {
        if (settings_open_) {
            skyroads::LauncherInput in = input;
            if (in.kind == skyroads::LauncherInput::Kind::Settings) {
                in.kind = skyroads::LauncherInput::Kind::Back;
            }
            const skyroads::SettingsResult r = settings_view_.handle(in);
            if (r.changed >= 0) {
                platform_.apply_setting(settings_view_.items()[std::size_t(r.changed)]);
                settings_view_.set_items(make_setting_items(
                    settings_, platform_.extended(), platform_.display_refresh_hz()));
                platform_.notify_settings_changed();
                ProductPersistence(std::filesystem::path(), store_.root())
                    .save_runtime_settings(settings_);
            }
            if (r.close) settings_open_ = false;
            return true;
        }
        const bool was_editing = view_.filter_editing();
        const skyroads::LauncherCommand command = view_.handle(input);
        if (was_editing != view_.filter_editing()) {
            platform_.set_text_input(view_.filter_editing());
        }
        using C = skyroads::LauncherCommand::Kind;
        switch (command.kind) {
        case C::None: return true;
        case C::Quit: return false;
        case C::Refresh:
            refresh();
            view_.set_status("Library updated");
            return true;
        case C::Import:
            try {
                const auto dest = library_.import(command.path);
                refresh();
                view_.set_status("Added " + dest.filename().string());
            } catch (const std::exception& error) {
                SDL_Log("import of %s failed: %s", command.path.c_str(), error.what());
                view_.set_status("That file couldn't be added.");
            }
            return true;
        case C::Edit:
            return edit_map(command.id, command.road);
        case C::NewPack:
            try {
                const std::string id = create_pack(command.text, nullptr);
                reopen(id, 0);
                view_.set_status("N adds a map, C copies maps in");
            } catch (const std::exception& error) {
                SDL_Log("new pack failed: %s", error.what());
                view_.set_status("The pack couldn't be made.");
            }
            platform_.set_text_input(false);
            return true;
        case C::CopyMaps:
            try {
                copy_maps(command);
            } catch (const std::exception& error) {
                SDL_Log("copy failed: %s", error.what());
                view_.set_status("Those maps couldn't be copied.");
            }
            platform_.set_text_input(false);
            return !platform_.quitting();
        case C::Pack:
            try {
                pack_action(command);
            } catch (const std::exception& error) {
                SDL_Log("pack change failed: %s", error.what());
                view_.set_status(error.what());
            }
            platform_.set_text_input(false);
            return !platform_.quitting();
        case C::Launch:
            launch(command.id, command.road);
            return !platform_.quitting();
        case C::Watch:
            if (auto run = run_to_watch(command.id, command.road)) {
                launch(command.id, 0, std::make_shared<const skyroads::RunRecord>(std::move(*run)));
            } else {
                view_.set_status("No run to watch yet.");
            }
            return !platform_.quitting();
        case C::Settings:
            settings_open_ = true;
            settings_view_.set_title("SETTINGS");
            settings_view_.set_footer("Arrows or click to change   Esc Back");
            settings_view_.set_items(make_setting_items(
                settings_, platform_.extended(), platform_.display_refresh_hz()));
            return true;
        }
        return true;
    }

    // ---------------------------------------------------------------- packs

    // Slots (game roads "ROAD07", pack maps "M0003") with a recorded run.
    std::set<std::string> slots_with_runs(const skyroads::LibraryEntry& entry) {
        std::set<std::string> slots;
        std::error_code ec;
        const auto dir = store_.installation_dir(entry) / "replays";
        for (const char* folder : {"best", "recent"}) {
            for (const auto& f : std::filesystem::directory_iterator(dir / folder, ec)) {
                const std::string name = f.path().filename().string();
                const auto dash = name.find('-');
                if (dash != std::string::npos) slots.insert(name.substr(0, dash));
            }
        }
        return slots;
    }

    // The run Watch plays for a road (1-based) or pack map: its best, else
    // the newest that still plays on it.
    std::optional<skyroads::RunRecord> run_to_watch(const std::string& id, std::size_t road) {
        const skyroads::LibraryEntry* entry = library_.find(id);
        if (entry == nullptr || road == 0) return std::nullopt;
        skyroads::ProductResources* resources = resources_for(*entry);
        if (resources == nullptr) return std::nullopt;
        skyroads::RunLibrary runs(store_.installation_dir(*entry));
        if (entry->pack) {
            if (!entry->pack_data || road > entry->pack_data->maps.size()) return std::nullopt;
            const auto& map = entry->pack_data->maps[road - 1];
            return runs.showcase(map.id, decoded(map.road, road));
        }
        return runs.showcase(skyroads::road_slot(static_cast<std::uint32_t>(road)), resources->roads().decode(road));
    }

    std::string game_title(const std::string& edition) const {
        for (const auto& e : library_.entries()) {
            if (!e.pack && e.report.profile && e.report.profile->id == edition) {
                return e.subtitle;  // "Xmas Special, English, 1993"
            }
        }
        return edition;
    }

    const skyroads::LibraryEntry* own_pack(const std::string& id) const {
        const skyroads::LibraryEntry* e = library_.find(id);
        return e && e->own_pack() ? e : nullptr;
    }

    // Shared art of a playable entry (a pack uses its base game's).
    skyroads::ProductResources* resources_for(const skyroads::LibraryEntry& entry) {
        if (!entry.provider || !entry.report.playable()) return nullptr;
        const std::string key = entry.pack ? entry.base_entry_id : entry.id;
        auto& resources = resources_[key];
        if (!resources) {
            skyroads::ProviderAssetReader reader(entry.provider);
            resources = std::make_unique<skyroads::ProductResources>(skyroads::ProductResources::load(reader));
        }
        return resources.get();
    }

    static skyroads::DecodedRoadLevel decoded(const skyroads::RoadDocument& road, std::size_t index) {
        skyroads::DecodedRoadLevel level;
        level.archive_index = index;
        level.config = road.config;
        level.palette = road.palette;
        level.rows = road.rows;
        return level;
    }

    // A pack's card picture: its title image, else its first map's world.
    std::vector<std::uint8_t> pack_thumbnail(const skyroads::LibraryEntry& entry) {
        const skyroads::Pack& pack = *entry.pack_data;
        if (const auto* png = pack.title_image()) {
            try {
                return skyroads::resize_cover(skyroads::decode_png(*png), 320, 200).pixels;
            } catch (const std::exception& error) {
                SDL_Log("title image of %s: %s", pack.details.name.c_str(), error.what());
            }
        }
        if (pack.maps.empty()) return {};
        try {
            skyroads::ProductResources* res = resources_for(entry);
            if (res == nullptr) return {};
            const skyroads::PackMap& first = pack.maps.front();
            const std::size_t world = std::size_t(std::clamp(first.look.world, 0, skyroads::kPackWorlds - 1));
            const auto art = looks_.visuals(res->visuals(), pack, first);
            const skyroads::GameplayVisualAssets& v = art ? *art : res->visuals();
            return skyroads::indexed_to_rgba(v.base_frame(world), v.palette(first.road.palette, world));
        } catch (const std::exception& error) {
            SDL_Log("pack picture of %s: %s", pack.details.name.c_str(), error.what());
            return {};
        }
    }

    skyroads::LauncherCard pack_card(const skyroads::LibraryEntry& e) {
        skyroads::LauncherCard c;
        c.id = e.id;
        c.title = e.title;
        c.subtitle = e.subtitle;
        c.source = e.source_label();
        c.pack = true;
        c.own_pack = e.own_pack();
        c.playable = e.report.playable() && e.provider != nullptr;
        if (!e.pack_data) return c;
        const skyroads::Pack& pack = *e.pack_data;
        c.author = pack.details.author;
        c.description = pack.details.description;
        c.roads = pack.maps.size();
        skyroads::RoadStats stats;
        std::set<std::string> runs;
        if (c.playable) {
            stats = skyroads::RoadStats(store_.installation_dir(e) / "stats.json");
            runs = slots_with_runs(e);
        }
        c.edition = pack.details.base_edition;
        for (const auto& m : pack.maps) {
            skyroads::LauncherMap lm;
            lm.id = m.id;
            lm.name = m.name;
            lm.section = m.section;
            lm.world = m.look.world;
            lm.game = m.look.game == pack.details.base_edition ? std::string() : m.look.game;
            lm.own_picture = !m.look.image.empty();
            if (lm.own_picture) {
                lm.look_label = "Own picture";
            } else {
                lm.look_label = "World " + std::to_string(m.look.world + 1);
                if (!lm.game.empty()) lm.look_label += " of " + game_title(lm.game);
            }
            const skyroads::RoadRecord& r = stats.road(m.id);
            lm.stats.attempts = r.attempts;
            lm.stats.completions = r.completions;
            lm.stats.best_ticks = r.best_ticks;
            lm.stats.ghost = runs.count(m.id) > 0;
            c.completed += r.completions ? 1u : 0u;
            c.maps.push_back(std::move(lm));
        }
        auto it = thumbnails_.find(e.id);
        if (it == thumbnails_.end()) it = thumbnails_.emplace(e.id, pack_thumbnail(e)).first;
        c.thumbnail = it->second;
        return c;
    }

    // Reloads the library after a change and shows the pack on `map`.
    void reopen(const std::string& id, std::size_t map) {
        thumbnails_.erase(id);
        preview_key_.clear();
        refresh();
        view_.select_id(id);
        view_.open_page(map);
    }

    // Makes a new pack of yours playing on `base` (a game entry).
    std::string create_pack(const std::string& name, const skyroads::LibraryEntry* base) {
        const std::string title = name.empty() ? "My pack" : name;
        skyroads::Pack pack = skyroads::Pack::create(title);
        if (base == nullptr) {
            for (const auto& e : library_.entries()) {
                if (!e.pack && e.report.playable() && e.report.profile) {
                    if (base == nullptr || e.report.profile->id == "classic-en") base = &e;
                }
            }
        }
        if (base != nullptr && base->report.profile) pack.details.base_edition = base->report.profile->id;
        std::filesystem::create_directories(library_.user_packs_root());
        pack.save(skyroads::unused_pack_folder(library_.user_packs_root(), title));
        return pack.details.id;
    }

    // The roads of a game or the maps of a pack, ready to go into a pack.
    std::vector<skyroads::PackMap> maps_from(const skyroads::LibraryEntry& source,
                                             const std::vector<std::size_t>& roads) {
        std::vector<skyroads::PackMap> out;
        if (source.pack) {
            for (std::size_t r : roads) {
                if (r >= 1 && r <= source.pack_data->maps.size()) out.push_back(source.pack_data->maps[r - 1]);
            }
            return out;
        }
        const auto all = skyroads::decode_roads_archive(source.provider->read_required("ROADS.LZS"));
        for (std::size_t r : roads) {
            if (r < 1 || r >= all.size() || !all[r].present) continue;
            skyroads::PackMap m;
            m.name = "Road " + std::to_string(r);
            m.look.world = int((r - 1) / 3);
            if (source.report.profile) m.look.game = source.report.profile->id;
            m.road = all[r];
            out.push_back(std::move(m));
        }
        return out;
    }

    void copy_maps(const skyroads::LauncherCommand& command) {
        const skyroads::LibraryEntry* source = library_.find(command.id);
        if (source == nullptr || (!source->pack && !source->provider)) return;
        std::string target = command.path;
        if (target.empty()) target = create_pack(command.text, source->pack ? library_.find(source->base_entry_id) : source);
        refresh();
        const skyroads::LibraryEntry* dest = own_pack(target);
        if (dest == nullptr) throw std::runtime_error("that pack can't be changed");
        skyroads::Pack pack = skyroads::Pack::load(dest->pack_folder);
        const std::size_t first = pack.maps.size();
        for (auto& m : maps_from(*source, command.roads)) {
            if (m.look.game == pack.details.base_edition) m.look.game.clear();
            // An own picture travels with the map.
            if (!m.look.image.empty() && source->pack_data) {
                const auto pic = source->pack_data->files.find(m.look.image);
                if (pic == source->pack_data->files.end()) {
                    m.look.image.clear();
                } else {
                    const std::string name = pack.next_map_id() + "BG.PNG";
                    pack.files[name] = pic->second;
                    m.look.image = name;
                }
            }
            const std::size_t at = pack.add_map(std::move(m.road), m.name, m.look);
            pack.maps[at].definitive_only = m.definitive_only;
        }
        const std::size_t added = pack.maps.size() - first;
        if (added == 0) return;
        pack.save(dest->pack_folder);
        reopen(target, first + 1);
        view_.set_status(added == 1 ? "Copied to " + pack.details.name
                                    : "Copied " + std::to_string(added) + " maps to " + pack.details.name);
        // One road copied: straight into the editor on the copy.
        if (added == 1 && !source->pack) edit_map(target, first + 1);
    }

    bool edit_map(const std::string& id, std::size_t map) {
        const skyroads::LibraryEntry* entry = own_pack(id);
        if (entry == nullptr || map == 0) return true;
        platform_.set_text_input(false);
        std::size_t shown = map - 1;
        try {
            EditorSession editor(options_, platform_, settings_, hooks_, store_, library_, *entry, map - 1);
            const bool keep_running = editor.run();
            shown = editor.current_map();
            if (!keep_running) return false;
        } catch (const std::exception& error) {
            SDL_Log("editor failed to open: %s", error.what());
            view_.set_status("The editor couldn't open this map.");
        }
        platform_.set_window_title("SkyRoads Definitive");
        platform_.set_ui_capture(true);
        reopen(id, shown + 1);
        return true;
    }

    void pack_action(const skyroads::LauncherCommand& command) {
        using A = skyroads::PackAction;
        const skyroads::LibraryEntry* entry = library_.find(command.id);
        if (entry == nullptr || !entry->pack_data) return;
        if (command.action == A::ExportZip) {
            platform_.ask_save_file("zip:" + entry->id, "ZIP archive", "zip", entry->title + ".zip");
            return;
        }
        if (command.action == A::EditCopy) {
            skyroads::Pack copy = *entry->pack_data;
            copy.details.id = skyroads::new_pack_id();
            std::filesystem::create_directories(library_.user_packs_root());
            copy.save(skyroads::unused_pack_folder(library_.user_packs_root(), copy.details.name));
            reopen(copy.details.id, 1);
            view_.set_status("This copy is yours to edit");
            return;
        }
        if (!entry->own_pack()) return;
        const std::filesystem::path folder = entry->pack_folder;
        skyroads::Pack pack = skyroads::Pack::load(folder);
        const std::size_t i = command.road ? command.road - 1 : 0;
        const bool has_map = command.road >= 1 && command.road <= pack.maps.size();
        std::size_t show = command.road;
        switch (command.action) {
        case A::NewMap: {
            skyroads::PackLook look;
            if (has_map) look = pack.maps[i].look;
            const std::size_t at = pack.add_map(skyroads::EditorDocument().road(),
                                                "Map " + std::to_string(pack.maps.size() + 1), look,
                                                has_map ? i + 1 : pack.maps.size());
            pack.save(folder);
            reopen(entry->id, at + 1);
            edit_map(command.id, at + 1);
            return;
        }
        case A::RenameMap:
            if (!has_map || command.text.empty()) return;
            pack.maps[i].name = command.text;
            pack.maps[i].road.name = command.text;
            break;
        case A::DuplicateMap:
            if (!has_map) return;
            show = pack.duplicate_map(i) + 1;
            break;
        case A::MoveUp:
            if (!has_map || i == 0) return;
            pack.move_map(i, i - 1);
            show = i;
            break;
        case A::MoveDown:
            if (!has_map || i + 1 >= pack.maps.size()) return;
            pack.move_map(i, i + 1);
            show = i + 2;
            break;
        case A::RemoveMap:
            if (!has_map) return;
            pack.remove_map(i);
            show = std::min(command.road, pack.maps.size());
            break;
        case A::SetSection:
            if (!has_map) return;
            pack.maps[i].section = command.text;
            break;
        case A::SetWorld:
            if (!has_map) return;
            if (!pack.maps[i].look.image.empty()) pack.files.erase(pack.maps[i].look.image);
            pack.maps[i].look.image.clear();
            pack.maps[i].look.world = std::clamp(command.value, 0, skyroads::kPackWorlds - 1);
            pack.maps[i].look.game = command.text == pack.details.base_edition ? std::string() : command.text;
            break;
        case A::ChoosePicture:
            if (!has_map) return;
            platform_.ask_open_file("bg:" + entry->id + ":" + pack.maps[i].id, "PNG picture", "png");
            return;
        case A::SetName:
            if (command.text.empty()) return;
            pack.details.name = command.text;
            break;
        case A::SetAuthor: pack.details.author = command.text; break;
        case A::SetDescription: pack.details.description = command.text; break;
        case A::ChooseTitleImage:
            platform_.ask_open_file("title:" + entry->id, "PNG picture", "png");
            return;
        case A::ClearTitleImage: pack.files.erase(skyroads::kPackTitleImage); break;
        case A::ExportDos: {
            const auto base = library_.find(entry->base_entry_id);
            if (base == nullptr) throw std::runtime_error("the base game is missing");
            const auto problems = pack.dos_export_problems(base->provider->read_required("ROADS.LZS"));
            if (!problems.empty()) {
                view_.set_status("Not for DOS: " + problems.front());
                return;
            }
            platform_.ask_save_file("dos:" + entry->id, "SkyRoads roads", "lzs", "ROADS.LZS");
            return;
        }
        case A::DeletePack: {
            // Kept in a "Deleted packs" folder, not destroyed.
            const auto bin = store_.root() / "Deleted packs";
            std::filesystem::create_directories(bin);
            std::filesystem::rename(folder, skyroads::unused_pack_folder(bin, folder.filename().string()));
            refresh();
            view_.set_status("Moved to Deleted packs");
            return;
        }
        case A::ExportZip:
        case A::EditCopy: return;
        }
        pack.save(folder);
        if (i == 0) thumbnails_.erase(entry->id);
        reopen(entry->id, show);
    }

    // A file chosen in a native dialog (title image, exports).
    void file_chosen(const ProductPlatform::FileChoice& choice) {
        if (choice.path.empty()) return;  // cancelled
        const auto colon = choice.tag.find(':');
        const std::string what = choice.tag.substr(0, colon);
        std::string id = choice.tag.substr(colon + 1);
        std::string map_id;
        if (const auto second = id.find(':'); second != std::string::npos) {
            map_id = id.substr(second + 1);
            id.resize(second);
        }
        const skyroads::LibraryEntry* entry = library_.find(id);
        if (entry == nullptr || !entry->pack_data) return;
        try {
            if (what == "title" && entry->own_pack()) {
                std::ifstream in(std::filesystem::u8path(choice.path), std::ios::binary);
                std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
                (void)skyroads::decode_png(bytes);  // must be a picture we can show
                skyroads::Pack pack = skyroads::Pack::load(entry->pack_folder);
                pack.files[skyroads::kPackTitleImage] = std::move(bytes);
                pack.save(entry->pack_folder);
                reopen(id, 0);
                view_.set_status("Title image set");
            } else if (what == "bg" && entry->own_pack()) {
                std::ifstream in(std::filesystem::u8path(choice.path), std::ios::binary);
                std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
                (void)skyroads::world_from_image(skyroads::decode_png(bytes));  // must work as a background
                skyroads::Pack pack = skyroads::Pack::load(entry->pack_folder);
                std::size_t index = pack.maps.size();
                for (std::size_t k = 0; k < pack.maps.size(); ++k) {
                    if (pack.maps[k].id == map_id) index = k;
                }
                if (index == pack.maps.size()) return;
                const std::string name = map_id + "BG.PNG";
                pack.files[name] = std::move(bytes);
                pack.maps[index].look.image = name;
                pack.save(entry->pack_folder);
                reopen(id, index + 1);
                view_.set_status("Background set");
            } else if (what == "zip") {
                std::filesystem::path out = std::filesystem::u8path(choice.path);
                if (out.extension().empty()) out += ".zip";
                entry->pack_data->export_zip(out);
                view_.set_status("Exported " + out.filename().u8string());
            } else if (what == "dos") {
                const auto base = library_.find(entry->base_entry_id);
                if (base == nullptr) return;
                const auto bytes = entry->pack_data->dos_roads_archive(base->provider->read_required("ROADS.LZS"));
                skyroads::write_file_atomic(std::filesystem::u8path(choice.path), bytes);
                view_.set_status("Saved ROADS.LZS for the original game");
            }
        } catch (const std::exception& error) {
            SDL_Log("%s for %s failed: %s", what.c_str(), entry->title.c_str(), error.what());
            view_.set_status(what == "title" || what == "bg" ? "That picture couldn't be used."
                                                             : "That couldn't be saved.");
        }
    }

    void launch(const std::string& id, std::size_t road = 0,
                std::shared_ptr<const skyroads::RunRecord> replay = nullptr) {
        const skyroads::LibraryEntry* entry = library_.find(id);
        if (entry == nullptr || !entry->report.playable()) return;
        platform_.set_ui_capture(false);
        platform_.set_text_input(false);
        try {
            LaunchTarget target{entry->provider,
                                store_.installation_dir(*entry),
                                entry->title, entry->report.profile,
                                entry->report.content_id};
            ProductOptions options = options_;
            options.start_road = road;
            options.replay = std::move(replay);
            if (entry->pack) {
                options.pack = entry->pack_data;
                options.pack_pictures = looks_.pictures(*entry->pack_data);
                if (options.start_road == 0 && options.replay == nullptr) options.start_road = 1;
            }
            run_game_session(options, platform_, settings_, hooks_,
                             store_.root(), target);
            preview_key_.clear();
            view_.set_status({});
        } catch (const std::exception& error) {
            SDL_Log("game failed to start: %s", error.what());
            view_.set_status("The game couldn't be started.");
        }
        platform_.set_window_title("SkyRoads Definitive");
        for (std::size_t a = 0;
             a < static_cast<std::size_t>(skyroads::ProductAction::Count); ++a) {
            (void)platform_.input().consume_pressed(
                static_cast<skyroads::ProductAction>(a));
        }
        platform_.set_ui_capture(true);
        refresh_completion();
    }

    std::size_t completion_for(const skyroads::LibraryEntry& entry) {
        try {
            skyroads::ProviderAssetReader reader(entry.provider);
            ProductPersistence persistence(store_.installation_dir(entry), store_.root());
            return persistence.load_config(reader).completed_level_count();
        } catch (const std::exception&) {
            return 0;
        }
    }

    std::vector<skyroads::LauncherRoad> roads_for(const skyroads::LibraryEntry& entry) {
        std::vector<skyroads::LauncherRoad> roads(skyroads::kPlayableLevelCount);
        try {
            skyroads::ProviderAssetReader reader(entry.provider);
            const auto archive = skyroads::RoadsArchive::parse(reader.read_required("ROADS.LZS"));
            const std::filesystem::path dir = store_.installation_dir(entry);
            ProductPersistence persistence(dir, store_.root());
            const skyroads::ProductConfig config = persistence.load_config(reader);
            const skyroads::RoadStats stats(dir / "stats.json");
            const std::set<std::string> runs = slots_with_runs(entry);
            for (std::size_t i = 0; i < roads.size(); ++i) {
                roads[i].present = archive.present(i + 1);
                roads[i].finished = config.road_completed[i];
                roads[i].attempts = stats.road(i).attempts;
                roads[i].completions = stats.road(i).completions;
                roads[i].best_ticks = stats.road(i).best_ticks;
                roads[i].ghost = runs.count(skyroads::road_slot(static_cast<std::uint32_t>(i + 1))) > 0;
            }
            if (entry.report.profile && entry.report.profile->demo.active()) {
                for (std::size_t i = std::size_t(entry.report.profile->demo.preview_roads);
                     i < roads.size(); ++i) {
                    roads[i].present = false;
                }
            }
        } catch (const std::exception&) {
        }
        return roads;
    }

    const std::vector<std::uint8_t>& road_select_art_for(const skyroads::LibraryEntry& entry) {
        (void)thumbnail_for(entry);
        return road_select_art_[entry.id];
    }

    const std::vector<std::uint8_t>& thumbnail_for(const skyroads::LibraryEntry& entry) {
        auto it = thumbnails_.find(entry.id);
        if (it != thumbnails_.end()) return it->second;
        std::vector<std::uint8_t> rgba;
        if (entry.report.playable()) {
            try {
                // The real title screen, composed from this edition's own
                // INTRO/ANIM/MAINMENU data exactly as its main menu shows it.
                skyroads::ProviderAssetReader reader(entry.provider);
                ProductContent content = ProductContent::load(reader);
                const skyroads::ProductUiSurface surface =
                    make_main_menu_surface(content.ui(), content.animation(), 0);
                rgba = skyroads::indexed_to_rgba(surface.pixels, surface.palette);
                // And its road-select background (world names, thumbnails).
                if (!content.ui().level_select.empty()) {
                    skyroads::ProductUiSurface roads;
                    skyroads::product_ui_draw_archive(
                        roads, content.ui().level_select[0], 0, false);
                    road_select_art_[entry.id] =
                        skyroads::indexed_to_rgba(roads.pixels, roads.palette);
                }
            } catch (const std::exception& error) {
                SDL_Log("thumbnail for %s failed: %s", entry.title.c_str(), error.what());
                rgba.clear();
            }
        }
        return thumbnails_.emplace(entry.id, std::move(rgba)).first->second;
    }

    void refresh() {
        library_.scan();
        log_library();
        refresh_completion();
    }

    // Identification details are for developers and bug reports, not for
    // the launcher: they go to the log.
    void log_library() const {
        for (const auto& e : library_.entries()) {
            SDL_Log("library: %s | %s | %s | %s | profile=%s | %s",
                    e.id.substr(0, 12).c_str(), e.title.c_str(), e.subtitle.c_str(),
                    e.source_label().c_str(),
                    e.report.profile ? e.report.profile->id.c_str() : "-",
                    skyroads::to_string(e.report.compatibility));
            if (e.report.profile) {
                for (const auto& l : e.report.profile->limitations) SDL_Log("  limitation: %s", l.c_str());
            }
            for (const auto& n : e.report.notes) SDL_Log("  note: %s", n.c_str());
            for (const auto& m : e.report.missing) SDL_Log("  missing: %s", m.c_str());
        }
    }

    void refresh_completion() {
        std::vector<skyroads::LauncherCard> cards;
        for (const auto& e : library_.entries()) {
            if (e.pack) {
                cards.push_back(pack_card(e));
                continue;
            }
            skyroads::LauncherCard c;
            c.id = e.id;
            c.title = e.title;
            c.subtitle = e.subtitle;
            c.source = e.source_label();
            c.compatibility = skyroads::to_string(e.report.compatibility);
            c.playable = e.report.playable() && e.provider != nullptr;
            if (e.report.profile) c.edition = e.report.profile->id;
            c.roads = e.report.road_count;
            if (e.report.profile) {
                c.language = e.report.profile->language;
                c.year = e.report.profile->year;
            }
            if (c.playable) {
                c.completed = completion_for(e);
                c.thumbnail = thumbnail_for(e);
                c.road_select_art = road_select_art_for(e);
                c.road_list = roads_for(e);
            }
            cards.push_back(std::move(c));
        }
        view_.set_cards(std::move(cards));
    }

    void draw(double t) {
        int w = 0;
        int h = 0;
        platform_.window_pixel_size(w, h);
        density_ = platform_.window_pixel_density();
        // Keep the software canvas cost bounded on 4K displays.
        canvas_scale_ = w > 2400 ? 2.0f : 1.0f;
        const int cw = std::max(320, int(w / canvas_scale_));
        const int ch = std::max(200, int(h / canvas_scale_));
        if (canvas_.width() != cw || canvas_.height() != ch) canvas_.resize(cw, ch);
        view_.draw(canvas_, t);
        std::size_t preview_road = 0;
        skyroads::UiRect preview_rect{};
        // The 3D preview is composited over the canvas, so it pauses while a
        // menu or prompt is open on top of the page.
        const bool preview = !settings_open_ && !view_.modal_open() &&
                             view_.road_preview(preview_road, preview_rect) &&
                             update_road_preview(preview_road, t);
        view_.set_watch_available(preview && preview_.replaying());
        if (settings_open_) {
            const int pw = std::min(canvas_.width() - 20, std::max(480, canvas_.width() * 60 / 100));
            const int ph = std::min(canvas_.height() - 20, std::max(400, canvas_.height() * 82 / 100));
            settings_area_ = {(canvas_.width() - pw) / 2, (canvas_.height() - ph) / 2, pw, ph};
            settings_view_.draw(canvas_, settings_area_, t, false);
        }
        if (preview && preview_.replaying()) {
            preview_.present_replay(platform_, canvas_, preview_rect, t - preview_started_);
        } else if (preview) {
            // No run yet: slow fly-through from the start of the road, looping.
            const double row = std::fmod((t - preview_started_) * 4.0,
                                         std::max<double>(1.0, double(preview_.rows())));
            preview_.present(platform_, canvas_, preview_rect, row, 3.5);
        } else {
            platform_.present_canvas(canvas_.pixels(), canvas_.width(), canvas_.height());
        }
    }

    bool update_road_preview(std::size_t road, double t) {
        const skyroads::LauncherCard* card = view_.selected();
        if (card == nullptr) return false;
        const std::string key = card->id + "#" + std::to_string(road);
        if (key == preview_key_) return preview_.ready();
        preview_key_ = key;
        preview_started_ = t;
        try {
            const skyroads::LibraryEntry* entry = library_.find(card->id);
            if (entry == nullptr) return false;
            skyroads::ProductResources* resources = resources_for(*entry);
            if (resources == nullptr) return false;
            if (entry->pack) {
                if (!entry->pack_data || road < 1 || road > entry->pack_data->maps.size()) return false;
                const skyroads::PackMap& map = entry->pack_data->maps[road - 1];
                const auto level = decoded(map.road, road);
                preview_.set_level(*resources, pack_scene_tag(map.look.world), level,
                                   looks_.visuals(resources->visuals(), *entry->pack_data, map));
                preview_.set_replay(skyroads::RunLibrary(store_.installation_dir(*entry)).showcase(map.id, level));
                return true;
            }
            const auto level = resources->roads().decode(road);
            preview_.set_level(*resources, road - 1, level);
            // The best run of this road, else the newest one.
            preview_.set_replay(skyroads::RunLibrary(store_.installation_dir(*entry))
                                    .showcase(skyroads::road_slot(static_cast<std::uint32_t>(road)), level));
            return true;
        } catch (const std::exception& error) {
            SDL_Log("road preview unavailable: %s", error.what());
            preview_ = RoadPreview{};
            return false;
        }
    }

    void write_canvas_ppm(const std::string& path) const {
        std::ofstream out(path, std::ios::binary);
        out << "P6\n" << canvas_.width() << ' ' << canvas_.height() << "\n255\n";
        const auto& px = canvas_.pixels();
        for (std::size_t i = 0; i < px.size(); i += 4) {
            out.put(char(px[i])).put(char(px[i + 1])).put(char(px[i + 2]));
        }
    }

    const ProductOptions& options_;
    ProductPlatform& platform_;
    skyroads::ProductRuntimeSettings& settings_;
    SessionHooks& hooks_;
    skyroads::UserDataStore& store_;
    skyroads::GameLibrary& library_;
    skyroads::LibraryView view_;
    skyroads::SettingsView settings_view_;
    bool settings_open_ = false;
    skyroads::UiRect settings_area_{};
    skyroads::UiCanvas canvas_;
    std::unordered_map<std::string, std::vector<std::uint8_t>> thumbnails_;
    std::unordered_map<std::string, std::vector<std::uint8_t>> road_select_art_;
    std::unordered_map<std::string, std::unique_ptr<skyroads::ProductResources>> resources_;
    RoadPreview preview_;
    LookResolver looks_{library_};
    BackgroundPictures pictures_{library_};
    std::string preview_key_;
    double preview_started_ = 0.0;
    float density_ = 1.0f;
    float canvas_scale_ = 1.0f;
};

} // namespace

int main(int argc, char** argv) {
    try {
        const ProductOptions options =
            parse_options(argc, argv);
        SdlLifetime sdl(!options.no_audio);
        trace("sdl-initialized");
        skyroads::UserDataStore store(user_data_root());
        skyroads::GameLibrary library(
            default_library_roots(options, store.root()));
        library.set_user_packs_root(store.root() / "packs");
        register_packaged_distributions(library);

        if (options.list_games) {
            library.scan();
            for (const auto& e : library.entries()) {
                std::cout << e.id.substr(0, 12) << "  " << e.title << " - "
                          << e.subtitle << "  ["
                          << skyroads::to_string(e.report.compatibility)
                          << "]  " << e.source_label() << '\n';
            }
            return 0;
        }

        const ProductPersistence shared(std::filesystem::path(), store.root());
        skyroads::ProductRuntimeSettings settings =
            shared.load_runtime_settings(compiled_product_runtime_platform());
        SessionHooks hooks;
        ProductPlatform platform(
            options.hidden,
            options.smoke_frames != 0,
            options.force_enhanced,
            options.force_faithful,
            options.force_no_interpolation,
            options.force_no_performance_overlay,
            options.original_resolution,
            options.force_no_widescreen,
            options.force_vga_aspect,
            options.capture_frame,
            settings,
            [&]() {
                if (hooks.settings_changed) hooks.settings_changed();
            },
            [&](bool suspended) {
                if (hooks.suspension_changed) hooks.suspension_changed(suspended);
            });

        platform.set_capture_after(options.capture_after);
        if (options.window_width > 0) platform.set_window_size(options.window_width, options.window_height);
        {
            ExtendedSettings extended = load_extended_settings(store.root() / "settings.json");
            if (options.crt > 0.0f) extended.crt = 2;
            platform.set_extended(extended);
            const std::filesystem::path file = store.root() / "settings.json";
            platform.set_extended_changed([&platform, file]() {
                save_extended_settings(file, platform.extended());
            });
        }
        // Direct launch: --assets (one distribution), --game (library
        // lookup), or any non-interactive verification mode.
        std::optional<LaunchTarget> direct;
        if (!options.asset_directory.empty()) {
            auto provider = open_distribution(options.asset_directory);
            skyroads::LibraryEntry entry;
            entry.report = skyroads::identify_installation(*provider);
            entry.id = entry.report.content_id;
            entry.provider = provider;
            direct = LaunchTarget{provider, store.installation_dir(entry),
                                  entry.report.profile ? entry.report.profile->title : "",
                                  entry.report.profile, entry.report.content_id};
        } else if (!options.game.empty() || options.smoke_frames != 0
        ) {
            library.scan();
            const skyroads::LibraryEntry* entry =
                options.game.empty() ? nullptr : library.find(options.game);
            if (entry == nullptr && options.game.empty()) {
                for (const auto& e : library.entries()) {
                    if (e.report.playable()) {
                        entry = &e;
                        break;
                    }
                }
            }
            if (entry == nullptr && !options.game.empty() &&
                std::filesystem::exists(options.game)) {
                auto provider = open_distribution(options.game);
                skyroads::LibraryEntry e;
                e.report = skyroads::identify_installation(*provider);
                e.id = e.report.content_id;
                e.provider = provider;
                direct = LaunchTarget{provider, store.installation_dir(e), {},
                                      e.report.profile, e.report.content_id};
            } else if (entry == nullptr) {
                throw std::runtime_error(
                    "no matching game in the library (use --list-games)");
            } else {
                if (!entry->report.playable()) {
                    throw std::runtime_error(
                        "selected game is not playable: " + entry->title);
                }
                direct = LaunchTarget{entry->provider,
                                      store.installation_dir(*entry),
                                      entry->title, entry->report.profile,
                                      entry->report.content_id};
            }
        }
        if (!options.edit_game.empty()) {
            library.scan();
            const skyroads::LibraryEntry* entry = library.find(options.edit_game);
            if (entry == nullptr || !entry->own_pack()) {
                throw std::runtime_error("--edit takes one of your packs: " + options.edit_game);
            }
            EditorSession editor(options, platform, settings, hooks, store, library, *entry,
                                 options.start_road ? options.start_road - 1u : 0u);
            editor.run();
            return 0;
        }
        if (direct) {
            return run_game_session(options, platform, settings, hooks,
                                    store.root(), *direct);
        }
        Launcher launcher(options, platform, settings, hooks, store, library);
        return launcher.run();
    } catch (const std::exception& error) {
        std::cerr
            << "skyroads: " << error.what() << '\n';
        return 1;
    }
}
