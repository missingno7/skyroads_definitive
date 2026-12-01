// Single interactive SDL3/OpenGL ES product shell.
#ifndef SKYROADS_ENABLE_DEVELOPMENT_VERIFY
#define SKYROADS_ENABLE_DEVELOPMENT_VERIFY 0
#endif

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
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "asset_provider.hpp"
#include "car_inside_tunnel.hpp"
#include "campaign_builder.hpp"
#include "edition.hpp"
#include "editor_document.hpp"
#include "editor_view.hpp"
#include "road_format.hpp"
#include "library.hpp"
#include "library_view.hpp"
#include "road_stats.hpp"
#include "settings_view.hpp"
#include "ui_canvas.hpp"
#include "demo_controller.hpp"
#include "faithful_frame.hpp"
#include "gameplay_audio.hpp"
#include "gameplay_completion_raster.hpp"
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

#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
#include "product_cold_replay.hpp"
#include "product_snapshot.hpp"
#endif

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
    skyroads::ProductFrameCadence frame_cadence =
        skyroads::ProductFrameCadence::Original36;
    bool timing_set = false;  // --timing given on the command line
    std::string game;                    // library id, profile id or path
    std::vector<std::string> library_dirs;
    std::size_t start_road = 0;          // 1..30, 0 = normal intro flow
    bool list_games = false;
    std::uint64_t smoke_frames = 0;
    std::size_t smoke_level = 0;
    bool hidden = false;
    bool no_audio = false;
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
    bool replay_realtime = false;
    std::string oracle_replay_tape;
    std::string native_snapshot;
    std::uint64_t snapshot_frames = 0;
#endif
    bool force_enhanced = false;
    bool force_faithful = false;
    bool force_no_interpolation = false;
    bool force_no_performance_overlay = false;
    bool original_resolution = false;
    bool force_no_widescreen = false;
    bool force_vga_aspect = false;
    std::string capture_frame;
    std::uint64_t capture_after = 0;  // presents to skip before capturing
    bool exit_after_game = false;     // return to the caller when the road ends
    bool playtest = false;            // editor playtest: no stats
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
    std::cout
        << "\n       "
        << executable
        << " --oracle-replay <detached.srcold>"
           " [--replay-realtime] [--assets <directory>] [--no-audio]\n\n"
           "       "
        << executable
        << " --native-snapshot <detached.srsnapshot>"
           " [--snapshot-frames N]"
           " [--enhanced|--faithful] [--original-resolution]"
           " [--no-interpolation] [--no-performance-overlay]"
           " [--no-widescreen] [--vga-aspect]"
           " [--capture-frame <output.ppm>]"
           " [--assets <directory>] [--no-audio]\n";
#endif
    std::cout
        << "\nWithout smoke options, boots the product-owned intro and menus.\n"
           "F1/Start opens the central presentation/audio settings overlay.\n"
           "\nLibrary and timing options:\n"
           "  --library <dir|zip>   add a game library location (repeatable)\n"
           "  --list-games          print the discovered library and exit\n"
           "  --game <id|profile|path>  bypass the launcher and start that game\n"
           "  --road N              start road N directly (1..30)\n"
           "  --assets <dir|zip>    play one distribution directly\n"
           "  --edit <id|profile|path>  open the track editor on that game\n"
           "  --crt                 optional CRT scanline filter (presentation only)\n"
           "  --timing original36|forged30  frame cadence (default original36:\n"
           "                        one 36 Hz tick per frame, as on fast DOS PCs)\n";
}

ProductOptions parse_options(int argc, char** argv) {
    ProductOptions result;
    for (int index = 1; index < argc; ++index) {
        const std::string option = argv[index];
        if (option == "--help" || option == "-h") {
            print_usage(argv[0]);
            std::exit(0);
        }
        if (option == "--timing" && index + 1 < argc) {
            const std::string value = argv[++index];
            result.timing_set = true;
            if (value == "original36") {
                result.frame_cadence = skyroads::ProductFrameCadence::Original36;
            } else if (value == "forged30") {
                result.frame_cadence = skyroads::ProductFrameCadence::Forged30;
            } else {
                throw std::invalid_argument("--timing must be original36 or forged30");
            }
            continue;
        }
        if (option == "--edit" && index + 1 < argc) {
            result.edit_game = argv[++index];
            continue;
        }
        if (option == "--crt") {
            result.crt = 0.7f;
            continue;
        }
        if (option == "--capture-after" && index + 1 < argc) {
            result.capture_after = parse_unsigned(argv[++index], "--capture-after");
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (option == "--replay-realtime") {
            result.replay_realtime = true;
            continue;
        }
#endif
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
            option == "--oracle-replay" ||
            option == "--native-snapshot" ||
            option == "--snapshot-frames" ||
#endif
            option == "--capture-frame") {
            if (index + 1 >= argc) {
                throw std::invalid_argument(
                    option + " requires a value");
            }
            const std::string value = argv[++index];
            if (option == "--assets") {
                result.asset_directory = value;
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
            } else if (option == "--oracle-replay") {
                result.oracle_replay_tape = value;
            } else if (option == "--native-snapshot") {
                result.native_snapshot = value;
            } else if (option == "--snapshot-frames") {
                result.snapshot_frames =
                    parse_unsigned(value, "--snapshot-frames");
                if (result.snapshot_frames == 0) {
                    throw std::out_of_range(
                        "--snapshot-frames must be positive");
                }
#endif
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
    if (result.smoke_frames != 0 &&
        !result.oracle_replay_tape.empty()) {
        throw std::invalid_argument(
            "--smoke-frames and --oracle-replay are mutually exclusive");
    }
    if (result.replay_realtime &&
        result.oracle_replay_tape.empty()) {
        throw std::invalid_argument(
            "--replay-realtime requires --oracle-replay");
    }
    const unsigned exclusive_modes =
        static_cast<unsigned>(result.smoke_frames != 0) +
        static_cast<unsigned>(
            !result.oracle_replay_tape.empty()) +
        static_cast<unsigned>(
            !result.native_snapshot.empty());
    if (exclusive_modes > 1u) {
        throw std::invalid_argument(
            "--smoke-frames, --oracle-replay, and "
            "--native-snapshot are mutually exclusive");
    }
    if (result.snapshot_frames != 0 &&
        result.native_snapshot.empty()) {
        throw std::invalid_argument(
            "--snapshot-frames requires --native-snapshot");
    }
#endif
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
    skyroads::ProductFrameCadence cadence =
        skyroads::ProductFrameCadence::Original36;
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
        "Faithful: the original 320x200 picture. Enhanced: real 3D geometry at any resolution.",
        {"Faithful 320x200", "Enhanced 3D"},
        s.presentation == skyroads::ProductPresentationMode::EnhancedGeometry ? 1 : 0);
    add("aspect", "PRESENTATION", "Pixel aspect", "VGA 4:3 stretches like a 1993 monitor.",
        {"VGA 4:3", "Square pixels"},
        s.pixel_aspect == skyroads::ProductPixelAspect::Square ? 1 : 0);
    add("widescreen", "PRESENTATION", "Widescreen", "Extends the enhanced view to the window width.",
        {"Off", "On"}, s.widescreen ? 1 : 0);
    add("interpolation", "PRESENTATION", "Smooth motion",
        "Interpolates between 36 Hz game states on fast displays (presentation only).",
        {"Off", "On"}, s.interpolation ? 1 : 0);
    int cap = 0;
    for (std::size_t i = 0; i < std::size(skyroads::kProductFrameLimitOrder); ++i) {
        if (skyroads::kProductFrameLimitOrder[i] == s.frame_limit) cap = int(i);
    }
    add("frame_cap", "PRESENTATION", "Frame rate cap", "Rendering rate; never changes gameplay.",
        {"Display (" + std::to_string(std::max(1, int(std::lround(display_hz)))) + " Hz)",
         "60 Hz", "120 Hz", "144 Hz", "165 Hz", "240 Hz", "Unlimited"}, cap);
    add("crt", "PRESENTATION", "CRT filter", "Scanlines and aperture mask on the indexed picture.",
        {"Off", "Light", "Strong"}, std::clamp(e.crt, 0, 2));
    add("perf", "PRESENTATION", "FPS / TPS counter", "Performance overlay.",
        {"Off", "On"}, s.performance_overlay ? 1 : 0);
    add("timing", "GAMEPLAY", "Frame timing",
        "Original 36 Hz: one tick per frame like a fast DOS PC. Forged 30 Hz: legacy cadence.",
        {"Original 36 Hz", "Forged 30 Hz"},
        e.cadence == skyroads::ProductFrameCadence::Forged30 ? 1 : 0);
    add("stereo", "AUDIO", "Sound effects", "Stereo pans effects by ship position.",
        {"Centered", "Stereo"}, s.stereo ? 1 : 0);
    add("mute", "AUDIO", "Mute", "Silences music and effects.", {"Off", "On"}, s.muted ? 1 : 0);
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
    } else if (item.key == "perf") {
        s.performance_overlay = v != 0;
    } else if (item.key == "timing") {
        e.cadence = v ? skyroads::ProductFrameCadence::Forged30
                      : skyroads::ProductFrameCadence::Original36;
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
        e.cadence = j["timing"].as_string("original36") == "forged30"
            ? skyroads::ProductFrameCadence::Forged30
            : skyroads::ProductFrameCadence::Original36;
    } catch (const std::exception&) {
    }
    return e;
}

void save_extended_settings(const std::filesystem::path& file, const ExtendedSettings& e) {
    skyroads::Json j = skyroads::Json::object();
    j["format"] = "skyroads-definitive-settings/1";
    j["crt"] = e.crt;
    j["timing"] = skyroads::to_string(e.cadence);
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        const std::string& oracle_replay_tape,
        bool replay_realtime,
#endif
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
          replay_realtime_(replay_realtime),
#endif
          capture_frame_(std::move(capture_frame)),
          settings_(&settings),
          settings_changed_(std::move(settings_changed)),
          suspension_changed_(std::move(suspension_changed)) {
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (!oracle_replay_tape.empty()) {
            cold_replay_ =
                skyroads::load_product_cold_replay_tape(
                    oracle_replay_tape);
            skyroads::product_force_oracle_runtime_settings(*settings_);
        }
#endif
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
            cold_replay_
                ? "SkyRoads Forged - ORACLE COLD REPLAY"
                :
#endif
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
        replay_start_ns_ = next_tick_ns_;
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

#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
    void set_import_frame_expectation(
        const skyroads::ProductSnapshotFixture* expectation) {
        if (expectation == nullptr &&
            import_frame_expectation_ != nullptr &&
            !import_frame_verified_) {
            throw std::runtime_error(
                "native import ended before its exact initial frame "
                "was presented");
        }
        import_frame_expectation_ = expectation;
        import_frame_verified_ = false;
    }
#endif

    bool cold_replay_active() const {
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        return cold_replay_.has_value();
#else
        return false;
#endif
    }

#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
    skyroads::ProductReplayBootstrap replay_bootstrap() const {
        if (!cold_replay_) {
            throw std::logic_error(
                "replay bootstrap requested outside replay");
        }
        return cold_replay_->bootstrap;
    }
#endif

    bool cold_replay_level_select() const {
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        return cold_replay_ &&
            cold_replay_->bootstrap ==
                skyroads::ProductReplayBootstrap::LevelSelect;
#else
        return false;
#endif
    }

    bool cold_replay_main_menu() const {
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        return cold_replay_ &&
            cold_replay_->bootstrap ==
                skyroads::ProductReplayBootstrap::MainMenu;
#else
        return false;
#endif
    }

    uint16_t replay_bootstrap_level() const {
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (!cold_replay_) {
            throw std::logic_error(
                "replay bootstrap level requested outside replay");
        }
        return cold_replay_->bootstrap_level;
#else
        return 0;
#endif
    }

    uint16_t replay_bootstrap_menu_cursor() const {
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (!cold_replay_) {
            throw std::logic_error(
                "replay bootstrap cursor requested outside replay");
        }
        return cold_replay_->bootstrap_menu_cursor;
#else
        return 0;
#endif
    }

    uint64_t cold_replay_ordinal() const {
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (!cold_replay_) {
            throw std::logic_error(
                "cold replay ordinal requested outside replay");
        }
        return replay_ordinal();
#else
        return 0;
#endif
    }

    uint64_t cold_replay_input_ordinal() const {
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (!cold_replay_ || !replay_last_event_ordinal_) {
            throw std::logic_error(
                "cold replay input ordinal is unavailable");
        }
        return *replay_last_event_ordinal_;
#else
        return 0;
#endif
    }

    int gameplay_timer_count_phase() const {
        // Smoke mode is a deterministic product seam, so it must not inherit
        // an arbitrary PIT phase from host-side asset loading and process
        // scheduling before the first road starts.
        if (smoke_) {
            return 0;
        }
        uint64_t timer_irqs = 0;
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (cold_replay_) {
            const uint64_t recorded_boundaries =
                replay_ordinal() +
                (cold_replay_->bootstrap ==
                         skyroads::ProductReplayBootstrap::LevelSelect
                     ? 1u
                     : 0u);
            timer_irqs = recorded_boundaries *
                skyroads::kProductTimerIrqsPerOuterFrame;
            return static_cast<int>(
                (static_cast<uint64_t>(
                     cold_replay_->bootstrap_timer_count) +
                 10u - timer_irqs % 10u) %
                10u);
        } else
#endif
        {
            // Interactive play pins the PIT phase at road start. Deriving it
            // from wall-clock time (as the Forged shell did) made forged30
            // gameplay depend on when the road was entered; original36 has
            // no phase dependence at all. See docs/TIMING.md.
            timer_irqs = 0;
        }
        return static_cast<int>((10u - timer_irqs % 10u) % 10u);
    }

    void wait_for_cold_replay_ordinal(uint64_t target) {
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (!cold_replay_) {
            throw std::logic_error(
                "cold replay wait requested outside replay");
        }
        if (replay_realtime_) {
            while (!quitting_ && replay_ordinal() < target) {
                pump_events();
                SDL_Delay(1);
            }
        } else if (!quitting_ && replay_ordinal() < target) {
            // Cold verification is an ordinal-driven simulation, not a
            // wall-clock benchmark.  Advance its clock exactly to the
            // requested boundary; a host scheduler delay must never skip
            // one of the target's observable 30 Hz frames.
            const uint64_t elapsed =
                (target * UINT64_C(1000000000) +
                 skyroads::kProductOuterFramesPerSecond - 1u) /
                skyroads::kProductOuterFramesPerSecond;
            replay_start_ns_ = SDL_GetTicksNS() - elapsed;
        }
        pump_events();
#else
        (void)target;
#endif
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
            cold_gameplay_present_started_ = false;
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
        pump_replay_timeline();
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
                if (!cold_replay_active()) {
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
        pump_replay_timeline();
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

    void set_frame_cadence(skyroads::ProductFrameCadence cadence) {
        frame_cadence_ = cadence;
    }

    const ExtendedSettings& extended() const { return extended_; }
    void set_extended(const ExtendedSettings& settings) {
        extended_ = settings;
        renderer_.set_crt_strength(crt_strength(extended_.crt));
    }
    void set_extended_changed(std::function<void()> callback) {
        extended_changed_ = std::move(callback);
    }
    // Applies one settings-view item to both settings records and persists.
    void apply_setting(const skyroads::SettingItem& item) {
        apply_setting_item(item, *settings_, extended_);
        renderer_.set_crt_strength(crt_strength(extended_.crt));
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
        const skyroads::GameplayScene& scene,
        const skyroads::ProductEnhancedRasterLayers& layers) {
        if (suspended_) return;
        make_current();
        int out_w = 0;
        int out_h = 0;
        window_pixel_size(out_w, out_h);
        renderer_.draw_rgba_canvas(api_, rgba.data(), width, height, out_w, out_h);
        if (pw > 8 && ph > 8) {
            auto packet = skyroads::make_product_presentation_packet(
                mesh, scene, scene, 1.0,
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
        }
        finish_present();
    }

    void present_indexed(
        const skyroads::IndexedFrame& pixels,
        const skyroads::GameplayPalette& palette,
        bool observe = true) {
        if (suspended_) return;
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (observe) verify_import_frame(pixels, palette);
#endif
        if (observe) record_replay_frame(pixels, palette);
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
        if (cold_replay_active() &&
            !cold_intro_boot_hold_done_ &&
            fade_in &&
            logical_ticks == 36u) {
            constexpr uint64_t base = 0;
            auto palette_at = [&](std::size_t step) {
                const int percentage = static_cast<int>(
                    step * 100u / steps);
                skyroads::GameplayPalette palette =
                    surface.palette;
                for (auto& color : palette) {
                    color.red = static_cast<uint8_t>(
                        static_cast<int>(color.red) *
                        percentage / 100);
                    color.green = static_cast<uint8_t>(
                        static_cast<int>(color.green) *
                        percentage / 100);
                    color.blue = static_cast<uint8_t>(
                        static_cast<int>(color.blue) *
                        percentage / 100);
                }
                return palette;
            };

            // The original clears mode 13h for frames 0..7, installs the
            // intro indices under the black DAC at frame 8, and exposes
            // fade Time=1 at frame 9.  Schedule those observable writes by
            // replay ordinal so host timing cannot move two palette values
            // into one 30 Hz frame.
            const skyroads::GameplayPalette black = palette_at(0);
            const skyroads::IndexedFrame cleared{};
            present_indexed(cleared, black);
            wait_for_cold_replay_ordinal(base + 8u);
            present_indexed(surface.pixels, black);
            for (std::size_t step = 1; step <= steps; ++step) {
                if (step % 6u == 3u) continue;
                const uint64_t target =
                    base + 8u + step - (step + 3u) / 6u;
                wait_for_cold_replay_ordinal(target);
                // intro.c:fade_palette promotes the interpolation to its
                // final value as soon as Esc is observed.  A replay key can
                // arrive while this verifier-owned ordinal scheduler is
                // waiting; do not continue publishing intermediate DAC
                // steps after that key.  Leave the edge intact so show_intro
                // subsequently takes its ordinary skipped-intro path.
                // The replay event belongs to the frame that has just
                // become visible.  The target sees Esc on the *following*
                // palette update, so retain that current frame before
                // promoting the DAC to its final value.
                if (input_.any_held_or_pressed() &&
                    cold_replay_ordinal() >
                        cold_replay_input_ordinal()) {
                    intro_fade_interrupted_ = true;
                    present_indexed(
                        surface.pixels, palette_at(steps));
                    return;
                }
                const skyroads::GameplayPalette palette =
                    palette_at(step);
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
                if (std::getenv("SKYROADS_REPLAY_TRACE") != nullptr) {
                    std::cerr << "intro-fade step=" << step
                              << " target=" << target
                              << " current="
                              << cold_replay_ordinal()
                              << " palette=0x" << std::hex
                              << skyroads::product_palette_digest(palette)
                              << std::dec << '\n';
                }
#endif
                present_indexed(surface.pixels, palette);
            }
            cold_intro_boot_hold_done_ = true;
            return;
        }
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
            // A 36 Hz palette producer is observed at the PortForge/original
            // 30 Hz frame boundary.  With the recovered cold-boot PIT phase,
            // Time values 3, 9, 15, ... fall wholly between two observable
            // frames.  Do not turn those transient writes into an extra
            // native presentation.
            const bool between_oracle_frames =
                cold_replay_active() && step % 6u == 3u;
            if (!between_oracle_frames) {
                if (cold_replay_active() &&
                    !cold_intro_boot_hold_done_ &&
                    fade_in && step == 0) {
                    const skyroads::IndexedFrame cleared{};
                    present_indexed(cleared, palette);
                } else {
                    present_indexed(surface.pixels, palette);
                }
            }
            pump_events();
            if (!smoke_ && step != steps) {
                std::uint64_t nanoseconds =
                    UINT64_C(1000000000) *
                    logical_ticks /
                    skyroads::kProductLogicalTicksPerSecond /
                    steps;
                const bool cold_boot_indices =
                    cold_replay_active() &&
                    !cold_intro_boot_hold_done_ &&
                    fade_in && step == 0;
                if (cold_boot_indices) {
                    // The original cold boot leaves seven complete 30 Hz
                    // intervals on the cleared mode-13h page, then installs
                    // the intro indices (still under a black DAC) at frame 8.
                    // Its first palette step follows at frame 9.  Resource
                    // loading in the native host occurs before its window
                    // clock starts, so preserve both writes explicitly.
                    // The first cleared frame has already consumed the
                    // initial replay ordinal.  Eight additional intervals
                    // place the next write at ordinal 9; waiting nine would
                    // incorrectly hold the black palette through frame 9.
                    nanoseconds =
                        UINT64_C(8) * UINT64_C(1000000000) /
                        skyroads::kProductOuterFramesPerSecond;
                    cold_intro_boot_hold_done_ = true;
                }
                next_step_ns += nanoseconds;
                bool cold_boot_indices_installed = false;
                while (!quitting_) {
                    if (cold_boot_indices &&
                        !cold_boot_indices_installed &&
                        replay_ordinal() >= 8u) {
                        present_indexed(surface.pixels, palette);
                        cold_boot_indices_installed = true;
                    }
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        // The exact imported indexed frame remains the proof baseline even
        // when the user selects enhanced presentation.
        verify_import_frame(pixels, palette);
#endif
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
                present_indexed(
                    display.pixels, display.palette, false);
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
                "SkyRoads Forged enhanced gameplay renderer active "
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
        if (cold_replay_active()) {
            /*
             * The DOS display routine publishes a completed page at the
             * outer-frame boundary.  The first gameplay page is exceptional:
             * the palette fade has already made it visible, so it must remain
             * latched for the following capture interval before simulation
             * may replace it.  Thereafter, wait for the next boundary before
             * publishing the page just drawn by the gameplay loop.
             *
             * This is deliberately driven by the independently recorded
             * oracle clock.  Candidate state is never copied from the tape.
             */
            if (!cold_gameplay_present_started_) {
                present(1.0);
                if (cold_replay_level_select()) {
                    cold_gameplay_present_started_ = true;
                    return;
                }
                const uint64_t target = replay_ordinal() + 1u;
                wait_for_cold_replay_ordinal(target);
                if (!quitting_) {
                    present(1.0);
                }
                cold_gameplay_present_started_ = true;
                return;
            }
            const uint64_t target = replay_ordinal() + 1u;
            wait_for_cold_replay_ordinal(target);
            if (!quitting_) {
                present(1.0);
            }
            return;
        }
        note_gameplay_tick();
        constexpr std::uint64_t second =
            UINT64_C(1000000000);
        // Frame period as a rational number of nanoseconds: Forged30 keeps
        // its calibrated 1/30 s; Original36 is five PIT interrupts
        // (5 * 6628 / 1193182 s), the exact spacing of Time edges.
        const bool forged = frame_cadence_ ==
            skyroads::ProductFrameCadence::Forged30;
        const std::uint64_t numerator = forged
            ? second
            : second * 5u * skyroads::kPitDivisor;
        const std::uint64_t denominator = forged
            ? skyroads::kProductOuterFramesPerSecond
            : skyroads::kPitInputHz;
        const std::uint64_t frame_floor = numerator / denominator;
        const std::uint64_t frame_remainder = numerator % denominator;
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
    skyroads::ProductFrameCadence frame_cadence_ =
        skyroads::ProductFrameCadence::Original36;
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
    void verify_import_frame(
        const skyroads::IndexedFrame& pixels,
        const skyroads::GameplayPalette& palette) {
        if (import_frame_expectation_ == nullptr ||
            import_frame_verified_) {
            return;
        }
        const auto& expected = *import_frame_expectation_;
        for (std::size_t index = 0;
             index < pixels.size(); ++index) {
            if (pixels[index] == expected.oracle_pixels[index]) {
                continue;
            }
            std::ostringstream message;
            message
                << "native import framebuffer mismatch at source frame "
                << expected.source_frame_ordinal
                << ", pixel " << index
                << " (x=" << (index % 320u)
                << ",y=" << (index / 320u)
                << "): oracle="
                << static_cast<unsigned>(
                       expected.oracle_pixels[index])
                << " native="
                << static_cast<unsigned>(pixels[index]);
            throw std::runtime_error(message.str());
        }
        for (std::size_t color = 0;
             color < palette.size(); ++color) {
            const std::array<std::uint8_t, 3> actual{{
                static_cast<std::uint8_t>(
                    (palette[color].red << 2u) |
                    (palette[color].red >> 4u)),
                static_cast<std::uint8_t>(
                    (palette[color].green << 2u) |
                    (palette[color].green >> 4u)),
                static_cast<std::uint8_t>(
                    (palette[color].blue << 2u) |
                    (palette[color].blue >> 4u)),
            }};
            for (std::size_t component = 0;
                 component < actual.size(); ++component) {
                const std::size_t byte = color * 3u + component;
                if (actual[component] ==
                    expected.oracle_palette[byte]) {
                    continue;
                }
                std::ostringstream message;
                message
                    << "native import palette mismatch at source frame "
                    << expected.source_frame_ordinal
                    << ", byte " << byte
                    << " (color=" << color
                    << ",component=" << component
                    << "): oracle="
                    << static_cast<unsigned>(
                           expected.oracle_palette[byte])
                    << " native="
                    << static_cast<unsigned>(actual[component]);
                throw std::runtime_error(message.str());
            }
        }
        import_frame_verified_ = true;
        std::cout
            << "PASS native-import-frame"
            << " source_frame=" << expected.source_frame_ordinal
            << " pixels=" << pixels.size()
            << " palette_bytes=" << expected.oracle_palette.size()
            << '\n';
    }

    uint64_t replay_ordinal() const {
        if (!cold_replay_) return 0;
        const uint64_t elapsed =
            SDL_GetTicksNS() - replay_start_ns_;
        // The original frame driver samples after delivering the first of
        // the six 180 Hz IRQs in its 30 Hz boundary.  Preserve that one-IRQ
        // phase instead of pretending the SDL construction instant is also
        // a PIT/frame boundary.
        constexpr uint64_t irq_phase_ns =
            UINT64_C(1000000000) / 180u;
        return std::min<uint64_t>(
            cold_replay_->end_ordinal,
            (elapsed + irq_phase_ns) *
                skyroads::kProductOuterFramesPerSecond /
                UINT64_C(1000000000));
    }

    static std::optional<ProductAction>
    replay_scancode_action(uint8_t base) {
        switch (base) {
        case 1: return ProductAction::Back;
        case 28: return ProductAction::Confirm;
        case 57: return ProductAction::Jump;
        case 59: return ProductAction::Overlay;
        case 72: return ProductAction::Up;
        case 75: return ProductAction::Left;
        case 77: return ProductAction::Right;
        case 80: return ProductAction::Down;
        default: return std::nullopt;
        }
    }

    void apply_replay_event(
        const skyroads::ProductColdReplayEvent& event) {
        replay_last_event_ordinal_ = event.ordinal;
        if (event.kind ==
            skyroads::ProductColdReplayEventKind::Keys) {
            for (uint8_t scan : event.scancodes) {
                const bool down = (scan & 0x80u) == 0;
                const auto action = replay_scancode_action(
                    static_cast<uint8_t>(scan & 0x7Fu));
                if (action) {
                    input_.set(
                        ProductInputSource::Replay,
                        *action, down);
                }
            }
            return;
        }
        if (!gameplay_active_) {
            // gomenu()/xgetch() is keyboard-only in the target. Recorded
            // pointer motion remains observable input provenance but cannot
            // move the level cursor.
            input_.release_source(ProductInputSource::ReplayMouse);
            return;
        }
        constexpr double dead_zone = 0.02;
        input_.set(
            ProductInputSource::ReplayMouse,
            ProductAction::Left,
            event.mouse_u < 0.5 - dead_zone);
        input_.set(
            ProductInputSource::ReplayMouse,
            ProductAction::Right,
            event.mouse_u > 0.5 + dead_zone);
        input_.set(
            ProductInputSource::ReplayMouse,
            ProductAction::Up,
            event.mouse_v < 0.5 - dead_zone);
        input_.set(
            ProductInputSource::ReplayMouse,
            ProductAction::Down,
            event.mouse_v > 0.5 + dead_zone);
        input_.set(
            ProductInputSource::ReplayMouse,
            ProductAction::Jump,
            (event.mouse_buttons & 1u) != 0);
    }

    void verify_stored_replay_frame(uint64_t next_ordinal) {
        if (!cold_replay_ || !replay_presented_) return;
        const uint64_t ordinal = replay_presented_ordinal_;
        const uint64_t last = std::min<uint64_t>(
            next_ordinal,
            cold_replay_->end_ordinal);
        for (uint64_t frame = ordinal;
             frame < last; ++frame) {
            const uint64_t expected =
                cold_replay_->frame_rgb_digests.at(
                    static_cast<std::size_t>(frame));
            const uint64_t expected_index =
                cold_replay_->frame_index_digests.at(
                    static_cast<std::size_t>(frame));
            const uint64_t expected_palette =
                cold_replay_->frame_palette_digests.at(
                    static_cast<std::size_t>(frame));
            const bool indexed_mismatch =
                expected_index != 0 &&
                replay_presented_index_digest_ != expected_index;
            const bool palette_mismatch =
                expected_palette != 0 &&
                replay_presented_palette_digest_ != expected_palette;
            const bool strict_vga =
                std::getenv("SKYROADS_REPLAY_STRICT_VGA") != nullptr;
            if (replay_presented_digest_ != expected ||
                (strict_vga &&
                 (indexed_mismatch || palette_mismatch))) {
                if (std::getenv("SKYROADS_REPLAY_DUMP") != nullptr) {
                    std::ofstream dump(
                        "native-replay-mismatch.ppm",
                        std::ios::binary | std::ios::trunc);
                    dump << "P6\n320 200\n255\n";
                    for (uint8_t index : replay_presented_pixels_) {
                        const auto& color =
                            replay_presented_palette_[index];
                        for (uint8_t component :
                             {color.red, color.green, color.blue}) {
                            const uint8_t expanded =
                                static_cast<uint8_t>(
                                    (component << 2) |
                                    (component >> 4));
                            dump.put(static_cast<char>(expanded));
                        }
                    }
                }
                std::ostringstream message;
                message
                    << "cold replay framebuffer mismatch at target frame "
                    << frame << ": expected 0x"
                    << std::hex << expected << " native 0x"
                    << replay_presented_digest_;
                if (expected_index != 0 ||
                    expected_palette != 0) {
                    message
                        << " index(expected=0x" << expected_index
                        << ",native=0x"
                        << replay_presented_index_digest_
                        << ") palette(expected=0x"
                        << expected_palette
                        << ",native=0x"
                        << replay_presented_palette_digest_
                        << ')';
                }
                SDL_SetWindowTitle(
                    window_,
                    "SkyRoads Forged - REPLAY FRAME MISMATCH");
                throw std::runtime_error(message.str());
            }
        }
        const std::string title =
            "SkyRoads Forged - ORACLE REPLAY frame " +
            std::to_string(ordinal) + " MATCH";
        SDL_SetWindowTitle(window_, title.c_str());
        replay_presented_ = false;
    }

    void pump_replay_timeline() {
        if (!cold_replay_) return;
        const uint64_t ordinal = replay_ordinal();
        if (replay_presented_ &&
            ordinal > replay_presented_ordinal_) {
            verify_stored_replay_frame(ordinal);
        }
        // A PortForge event at ordinal N is delivered before the original
        // executes the work that publishes gameplay page N.  Our product
        // loop draws that page before waiting on boundary N, so gameplay
        // input must be latched while it is still preparing that page.
        // Menu code publishes directly at the boundary and keeps the
        // ordinary, non-lookahead event ordering.
        const uint64_t event_ordinal =
            gameplay_active_ &&
                ordinal < cold_replay_->end_ordinal
            ? ordinal + 1u
            : ordinal;
        while (replay_event_cursor_ <
                   cold_replay_->events.size() &&
               cold_replay_->events[replay_event_cursor_].ordinal <=
                   event_ordinal) {
            apply_replay_event(
                cold_replay_->events[replay_event_cursor_++]);
        }
        if (ordinal >= cold_replay_->end_ordinal) {
            if (replay_presented_) {
                verify_stored_replay_frame(ordinal);
            }
            if (!replay_finished_reported_) {
                SDL_SetWindowTitle(
                    window_,
                    "SkyRoads Forged - ORACLE COLD REPLAY PASS");
                std::cout
                    << "PASS oracle-cold-replay frames="
                    << cold_replay_->end_ordinal
                    << " target="
                    << cold_replay_->target_sha256 << '\n';
                replay_finished_reported_ = true;
            }
            quitting_ = true;
        }
    }

    void record_replay_frame(
        const skyroads::IndexedFrame& pixels,
        const skyroads::GameplayPalette& palette) {
        if (!cold_replay_) return;
        const uint64_t ordinal = replay_ordinal();
        if (ordinal >= cold_replay_->end_ordinal) return;
        if (replay_presented_ &&
            replay_presented_ordinal_ != ordinal) {
            verify_stored_replay_frame(ordinal);
        }
        replay_presented_ = true;
        replay_presented_ordinal_ = ordinal;
        replay_presented_digest_ =
            skyroads::product_indexed_rgb_digest(
                pixels, palette);
        replay_presented_index_digest_ =
            skyroads::product_index_digest(pixels);
        replay_presented_palette_digest_ =
            skyroads::product_palette_digest(palette);
        replay_presented_pixels_ = pixels;
        replay_presented_palette_ = palette;
    }
#else
    uint64_t replay_ordinal() const {
        return 0;
    }

    void pump_replay_timeline() {}

    void record_replay_frame(
        const skyroads::IndexedFrame&,
        const skyroads::GameplayPalette&) {}
#endif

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
        return settings_->performance_overlay &&
            !cold_replay_active();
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

    void run_settings_overlay_from_game() {
        if (!has_overlay_base_ && !has_last_gameplay_) return;
        skyroads::SettingsView view;
        view.set_title("SETTINGS");
        view.set_footer("ARROWS / CLICK change    ESC or F1 resume");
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
    bool replay_realtime_ = false;
#endif
    std::string capture_frame_;
public:
    void set_capture_after(std::uint64_t presents) { capture_skip_ = presents; }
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
    std::optional<skyroads::ProductColdReplayTape> cold_replay_;
    const skyroads::ProductSnapshotFixture*
        import_frame_expectation_ = nullptr;
    bool import_frame_verified_ = false;
    std::size_t replay_event_cursor_ = 0;
    std::optional<uint64_t> replay_last_event_ordinal_;
    bool replay_presented_ = false;
    bool replay_finished_reported_ = false;
    uint64_t replay_presented_ordinal_ = 0;
    uint64_t replay_presented_digest_ = 0;
    uint64_t replay_presented_index_digest_ = 0;
    uint64_t replay_presented_palette_digest_ = 0;
    skyroads::IndexedFrame replay_presented_pixels_{};
    skyroads::GameplayPalette replay_presented_palette_{};
#endif
    uint64_t replay_start_ns_ = 0;
    bool cold_gameplay_present_started_ = false;
    bool cold_intro_boot_hold_done_ = false;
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

std::vector<uint8_t> serialize_road(
    const skyroads::DecodedRoadLevel& level) {
    std::vector<uint8_t> bytes;
    bytes.reserve(level.decoded_byte_count());
    for (const skyroads::RoadRow& row : level.rows) {
        for (uint16_t word : row) {
            bytes.push_back(static_cast<uint8_t>(word));
            bytes.push_back(static_cast<uint8_t>(word >> 8));
        }
    }
    return bytes;
}

class SdlGameplayVideo final
    : public skyroads::AppVideoAdapter {
public:
    SdlGameplayVideo(
        ProductPlatform& platform,
        GameplayBridgeState& bridge)
        : platform_(&platform),
          bridge_(&bridge) {}

#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
    void set_import_presentation(
        const skyroads::NativeImportState* state_import) {
        snapshot_hud_pending_ = state_import != nullptr;
        snapshot_hud_active_ = false;
        import_frame_pending_ = state_import != nullptr;
        presentation_ = {};
        if (state_import == nullptr) return;
        presentation_ = state_import->faithful_vga;
        if (!presentation_.initialized) {
            throw std::runtime_error(
                "native import has no faithful VGA presentation state");
        }
        snapshot_speed_ = state_import->displayed_speed;
        snapshot_oxygen_ = state_import->displayed_oxygen;
        snapshot_fuel_ = state_import->displayed_fuel;
    }
#endif

    int gameplay_timer_count_phase() const override {
        return platform_->gameplay_timer_count_phase();
    }

    uint32_t initial_gameplay_timer_intervals() const override {
        if (platform_->smoke()) {
            return 1u;
        }
        return platform_->cold_replay_level_select()
            ? 1u
            : 2u;
    }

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
        level_ = level;
        trek_ = &trek;
        visuals_ = &visuals;
        frame_ = bootstrap;
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (snapshot_hud_pending_) {
            std::copy_n(
                presentation_.visible_pixels.begin(),
                snapshot_hud_frame_.size(),
                snapshot_hud_frame_.begin());
            frame_ = snapshot_hud_frame_;
            snapshot_hud_active_ = true;
            snapshot_hud_pending_ = false;
        } else {
            snapshot_hud_active_ = false;
            presentation_ = {};
        }
#else
        presentation_ = {};
#endif
        palette_ = palette;
        game_palette_ = palette;
        road_bytes_ = serialize_road(level_);
        config_ = skyroads::product_gameplay_config(
            level_, true);
        geometry_ =
            skyroads::DecodedLevelGeometry::decode(
                level_, playable_level_);
        mesh_ =
            skyroads::build_product_scene_mesh(geometry_);
        scene_builder_ =
            std::make_unique<skyroads::GameplaySceneBuilder>(
                geometry_, palette_, config_);
        previous_scene_.reset();
        current_scene_.reset();
        has_ship_position_ = false;
        // Road-end page pacing belongs only to the completed level.  Leaving
        // this set makes every normal page flip in the next level render an
        // extra frame and wait at the 36 Hz road-end cadence.
        road_end_active_ = false;
        road_end_base_ordinal_ = 0;
        scene_tick_ = 0;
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
        return jump_pose(vertical_velocity, height);
    }

    uint16_t select_turn_pose(
        uint16_t cross_road_coordinate) override {
        return turn_pose(cross_road_coordinate);
    }

    void draw_opening_ship(
        const skyroads::GameplayOpeningShip& opening) override {
        frame_ = visuals_->base_frame(world_);
        palette_ =
            visuals_->palette(level_.palette, world_);
        const skyroads::IndexedShipFrame ship =
            visuals_->ship_frame(opening.sprite_index);
        const skyroads::FaithfulVideoInput video{
            opening.screen_x,
            opening.screen_y,
            opening.screen_z,
            0,
            true,
            frame_.data(),
            skyroads::kFaithfulVideoBytes,
            {
                road_bytes_.data(),
                road_bytes_.size(),
                0,
            },
            ship.pixels.data(),
            ship.pixels.size(),
        };
        const skyroads::FaithfulVideoResult playfield =
            skyroads::render_faithful_video_presented(
                *trek_, video, presentation_);
        std::copy(
            playfield.pixels.begin(),
            playfield.pixels.end(),
            frame_.begin());
        skyroads::faithful_frame_detail::draw_number(
            frame_, 96, 156,
            static_cast<uint16_t>(
                static_cast<uint16_t>(
                    level_.config.gravity - uint16_t{3}) *
                uint16_t{100}),
            4);
        skyroads::FaithfulFrameResult result;
        result.pixels = frame_;
        result.palette = palette_;
        result.playfield = playfield;
        result.ship_frame = opening.sprite_index;
        set_native_billboard_positions(
            result,
            static_cast<int>(opening.screen_x),
            opening.screen_z,
            0);
        skyroads::commit_faithful_presented_frame(
            presentation_, result.pixels);
        const skyroads::GameplayState opening_state =
            skyroads::initial_gameplay_state(config_);
        update_enhanced_presentation(
            opening_state, result, false);
        if (!platform_->cold_replay_active()) {
            if (!platform_->enhanced_presentation()) {
                platform_->present_indexed(frame_, palette_);
            }
        }
    }

    void palette_transition(
        skyroads::GameplayPaletteTransition transition,
        uint16_t ticks) override {
        skyroads::ProductUiSurface screen{
            frame_, palette_,
        };
        if (platform_->cold_replay_active() &&
            transition ==
                skyroads::GameplayPaletteTransition::FadeIn &&
            ticks == 36u) {
            const bool first_cold_gameplay_fade =
                cold_gameplay_fade_ins_++ == 0u;
            const uint64_t base =
                platform_->cold_replay_ordinal();
            auto surface_at = [&](std::size_t time) {
                skyroads::ProductUiSurface faded = screen;
                const int percentage =
                    static_cast<int>(time * 100u / 36u);
                for (auto& color : faded.palette) {
                    color.red = static_cast<uint8_t>(
                        static_cast<int>(color.red) *
                        percentage / 100);
                    color.green = static_cast<uint8_t>(
                        static_cast<int>(color.green) *
                        percentage / 100);
                    color.blue = static_cast<uint8_t>(
                        static_cast<int>(color.blue) *
                        percentage / 100);
                }
                return faded;
            };
            if (first_cold_gameplay_fade) {
                platform_->wait_for_cold_replay_ordinal(base + 1u);
            }
            skyroads::ProductUiSurface faded = surface_at(0);
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
            if (std::getenv("SKYROADS_REPLAY_TRACE") != nullptr) {
                std::cerr << "game-fade time=0 palette=0x"
                          << std::hex
                          << skyroads::product_palette_digest(
                                 faded.palette)
                          << std::dec << '\n';
            }
#endif
            platform_->present_indexed(
                faded.pixels, faded.palette);
            for (std::size_t time = 1; time <= 36; ++time) {
                const bool restored_selector =
                    first_cold_gameplay_fade &&
                    platform_->cold_replay_level_select();
                if (restored_selector) {
                    if (time < 2u || time % 6u == 1u) continue;
                } else if (first_cold_gameplay_fade) {
                    if (time % 6u == 5u) continue;
                } else if (time % 6u == 2u) {
                    continue;
                }
                const uint64_t target = restored_selector
                    ? base + time - (time - 1u) / 6u
                    : first_cold_gameplay_fade
                        ? base + 1u + time - (time + 1u) / 6u
                        : base + time - (time + 4u) / 6u;
                platform_->wait_for_cold_replay_ordinal(target);
                faded = surface_at(time);
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
                if (std::getenv("SKYROADS_REPLAY_TRACE") != nullptr) {
                    std::cerr << "game-fade time=" << time
                              << " palette=0x" << std::hex
                              << skyroads::product_palette_digest(
                                     faded.palette)
                              << std::dec << '\n';
                }
#endif
                platform_->present_indexed(
                    faded.pixels, faded.palette);
            }
            return;
        }
        if (platform_->cold_replay_active() &&
            transition ==
                skyroads::GameplayPaletteTransition::FadeOut &&
            ticks == 36u) {
            const uint64_t base =
                platform_->cold_replay_ordinal();
            auto surface_at = [&](std::size_t time) {
                skyroads::ProductUiSurface faded = screen;
                // game.c calls fade(game_palette, 0, 36), not fade() on
                // the crash-effect palette left by the final display().
                faded.palette = game_palette_;
                const int percentage =
                    static_cast<int>(time * 100u / 36u);
                for (auto& color : faded.palette) {
                    color.red = static_cast<uint8_t>(
                        static_cast<int>(color.red) +
                        (-static_cast<int>(color.red)) *
                            percentage / 100);
                    color.green = static_cast<uint8_t>(
                        static_cast<int>(color.green) +
                        (-static_cast<int>(color.green)) *
                            percentage / 100);
                    color.blue = static_cast<uint8_t>(
                        static_cast<int>(color.blue) +
                        (-static_cast<int>(color.blue)) *
                            percentage / 100);
                }
                return faded;
            };
            if (platform_->cold_replay_level_select()) {
                platform_->wait_for_cold_replay_ordinal(base + 1u);
                platform_->present_indexed(
                    screen.pixels, game_palette_);
                for (std::size_t time = 2; time <= 36; ++time) {
                    if (time % 6u == 1u) continue;
                    const uint64_t target =
                        base + time - (time - 1u) / 6u;
                    platform_->wait_for_cold_replay_ordinal(target);
                    const skyroads::ProductUiSurface faded =
                        surface_at(time);
                    platform_->present_indexed(
                        faded.pixels, faded.palette);
                }
                return;
            }
            for (std::size_t time = 1; time <= 36; ++time) {
                // At this cold-replay phase Time values 2,8,14,... are
                // overwritten between two recorded 30 Hz boundaries.  The
                // first nonzero fade value becomes observable two
                // boundaries after the final gameplay page.
                if (time % 6u == 2u) continue;
                const uint64_t target =
                    base + 1u + time - (time + 4u) / 6u;
                platform_->wait_for_cold_replay_ordinal(target);
                const skyroads::ProductUiSurface faded =
                    surface_at(time);
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
                if (std::getenv("SKYROADS_REPLAY_TRACE") != nullptr) {
                    std::cerr << "game-fade-out time=" << time
                              << " target=" << target
                              << " palette=0x" << std::hex
                              << skyroads::product_palette_digest(
                                     faded.palette)
                              << std::dec << '\n';
                }
#endif
                platform_->present_indexed(
                    faded.pixels, faded.palette);
            }
            return;
        }
        if (!platform_->cold_replay_active() &&
            platform_->enhanced_presentation() &&
            previous_scene_ && current_scene_) {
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
                    frame_, faded, mesh_,
                    *previous_scene_, *current_scene_,
                    *enhanced_raster_layers_, 1.0);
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        skyroads::FaithfulFrameResult result;
        if (import_frame_pending_) {
            result.pixels = presentation_.visible_pixels;
            result.palette = palette_;
            std::copy_n(
                presentation_.visible_pixels.begin(),
                result.playfield.pixels.size(),
                result.playfield.pixels.begin());
            result.playfield.car_offset =
                presentation_.last_car_offset;
            result.playfield.shadow_offset =
                presentation_.last_shadow_offset;
            std::copy_n(
                presentation_.last_car_mask.begin(),
                presentation_.last_car_mask.size() - 1u,
                result.playfield.car_mask.begin());
            result.playfield.car_mask.back() =
                presentation_.current_car_mask_tail;
            uint16_t ignored_screen_height =
                static_cast<uint16_t>(
                    (state.position.z -
                     (sticky ? uint16_t{128} : uint16_t{0})) /
                    128u);
            result.ship_frame = ship_frame(
                state,
                inside_tunnel(state),
                ignored_screen_height);
            const int imported_screen_x =
                static_cast<int>(state.position.y / 128u) +
                std::array<int, 7>{{-1, -1, -1, 0, 1, 2, 4}}[
                    turn_pose(state.position.y)];
            const bool imported_inside = inside_tunnel(state);
            const uint16_t imported_left = static_cast<uint16_t>(
                state.position.y - 7u * 128u);
            const uint16_t imported_right = static_cast<uint16_t>(
                state.position.y + 7u * 128u);
            const uint16_t imported_surface = std::max(
                surface_height(state, imported_left, imported_inside),
                surface_height(state, imported_right, imported_inside));
            const uint16_t imported_shadow =
                state.burning_time != 0
                ? UINT16_C(0x7FFF)
                : static_cast<uint16_t>(
                      static_cast<uint16_t>(
                          state.position.z - imported_surface) /
                      128u);
            set_native_billboard_positions(
                result, imported_screen_x,
                ignored_screen_height, imported_shadow);
            import_frame_pending_ = false;
        } else {
            result = render_state(state, sticky);
        }
#else
        const skyroads::FaithfulFrameResult result =
            render_state(state, sticky);
#endif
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
        road_end_base_ordinal_ =
            platform_->cold_replay_active()
            ? platform_->cold_replay_ordinal()
            : 0;
    }

    uint16_t road_end_clock_advance(
        uint16_t current) const override {
        if (platform_->cold_replay_level_select() &&
            static_cast<uint16_t>(current + 1u) % 6u == 4u) {
            return 2;
        }
        return 1;
    }

    void switch_pages(uint16_t visible_page) override {
        visible_page_ = visible_page;
        if (!road_end_active_) return;
        if (platform_->cold_replay_active()) {
            const std::size_t time = bridge_->state.clock;
            const uint64_t target =
                road_end_base_ordinal_ + time + 1u -
                (time + 2u) / 6u;
            platform_->wait_for_cold_replay_ordinal(target);
            present(1.0);
            return;
        }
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
        if (platform_->cold_replay_level_select() &&
            ticks == skyroads::kGameplayCompletionDelayTicks) {
            const uint64_t target =
                platform_->cold_replay_ordinal() + 23u;
            while (!platform_->quitting() &&
                   platform_->cold_replay_ordinal() < target) {
                platform_->wait_for_cold_replay_ordinal(
                    platform_->cold_replay_ordinal() + 1u);
                completion_enhanced_presentations_ +=
                    present(1.0) ? 1u : 0u;
            }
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

    void smoke_draw_both_paths() {
        if (!current_scene_ || !previous_scene_) {
            throw std::logic_error(
                "SDL smoke has no gameplay scene");
        }
        platform_->present_indexed(frame_, palette_);
        platform_->present_enhanced_for_smoke(
            mesh_, *previous_scene_, *current_scene_,
            *enhanced_raster_layers_);
    }

private:
    void update_enhanced_presentation(
        const skyroads::GameplayState& state,
        const skyroads::FaithfulFrameResult& result,
        bool sticky) {
        frame_ = result.pixels;
        palette_ = result.palette;
        if (!enhanced_raster_layers_) {
            enhanced_raster_layers_ =
                std::make_unique<skyroads::ProductEnhancedRasterLayers>();
        }
        make_enhanced_raster_layers(
            result, *enhanced_raster_layers_);
        const float ship_x = result.native_ship_x;
        const float ship_y = result.native_ship_y;
        const float shadow_x = result.native_shadow_x;
        const float shadow_y = result.native_shadow_y;
        if (!has_ship_position_) {
            previous_ship_x_ = ship_x;
            previous_ship_y_ = ship_y;
            previous_shadow_x_ = shadow_x;
            previous_shadow_y_ = shadow_y;
            has_ship_position_ = true;
        } else {
            previous_ship_x_ = current_ship_x_;
            previous_ship_y_ = current_ship_y_;
            previous_shadow_x_ = current_shadow_x_;
            previous_shadow_y_ = current_shadow_y_;
        }
        current_ship_x_ = ship_x;
        current_ship_y_ = ship_y;
        current_shadow_x_ = shadow_x;
        current_shadow_y_ = shadow_y;
        enhanced_raster_layers_->previous_ship_x =
            previous_ship_x_;
        enhanced_raster_layers_->previous_ship_y =
            previous_ship_y_;
        enhanced_raster_layers_->current_ship_x =
            current_ship_x_;
        enhanced_raster_layers_->current_ship_y =
            current_ship_y_;
        enhanced_raster_layers_->previous_shadow_x =
            previous_shadow_x_;
        enhanced_raster_layers_->previous_shadow_y =
            previous_shadow_y_;
        enhanced_raster_layers_->current_shadow_x =
            current_shadow_x_;
        enhanced_raster_layers_->current_shadow_y =
            current_shadow_y_;

        skyroads::GameplayPersistent presentation_persistent{};
        presentation_persistent.on_ground =
            state.position.z <= skyroads::kGameplayGround ? 1u : 0u;
        presentation_persistent.sticky = sticky ? 1u : 0u;
        skyroads::SceneTransition transition;
        transition.visible_page = visible_page_;
        const skyroads::GameplayScene next =
            scene_builder_->build(
                state, presentation_persistent,
                scene_tick_++, transition);
        if (current_scene_) {
            previous_scene_ = *current_scene_;
        } else {
            previous_scene_ = next;
        }
        current_scene_ = next;
        platform_->set_overlay_base(frame_, palette_);
    }
    void make_enhanced_raster_layers(
        const skyroads::FaithfulFrameResult& frame,
        skyroads::ProductEnhancedRasterLayers& layers) const {
        layers = {};
        layers.background = visuals_->world_frame(world_);
        layers.foreground = frame.pixels;

        // DASHBRD starts at row 129. Its first nine rows use the asset's
        // local index zero as a colour key over the world; below row 138 the
        // cockpit has an opaque black backing. Never infer this alpha from
        // the already-composited WORLD or VGA frame.
        const skyroads::IndexedPicture& dashboard =
            visuals_->dashboard().pictures.front();
        for (std::size_t y = 129; y < skyroads::kFaithfulHeight; ++y) {
            for (std::size_t x = 0;
                 x < skyroads::kFaithfulWidth; ++x) {
                const std::size_t at =
                    y * skyroads::kFaithfulWidth + x;
                const std::size_t source =
                    (y - 129u) * skyroads::kFaithfulWidth + x;
                if (y >= skyroads::kFaithfulDashboardY ||
                    dashboard.pixels[source] != 0) {
                    layers.cockpit_mask[at] = 1;
                }
            }
        }

        // Keep the enhanced ship as the compact, native CARS.LZS sprite.
        // Its original frame remains discrete, while the renderer places the
        // billboard at an independently interpolated position and lets the
        // native terrain depth buffer handle tunnel occlusion.
        layers.ship_pixels =
            visuals_->ship_raster(frame.ship_frame);
        layers.ship_visible = std::any_of(
            layers.ship_pixels.begin(), layers.ship_pixels.end(),
            [](uint8_t pixel) { return pixel != 0; });

        // 33FD is the exact 29x9 shadow admission stencil. Preserve that
        // compact shape and let the GPU darken the native road below it.
        // Sampling frame.pixels here would leak ship colours whenever the
        // shadow and ship rectangles overlap.
        for (std::size_t row = 0;
             row < skyroads::kFaithfulShadowHeight; ++row) {
            for (std::size_t column = 0;
                 column < skyroads::kFaithfulCarWidth; ++column) {
                const std::size_t mask_at =
                    (skyroads::kFaithfulCarHeight + row) *
                        skyroads::kFaithfulCarWidth +
                    column;
                if (frame.playfield.car_mask[mask_at] == 2) {
                    layers.shadow_pixels[
                        row * skyroads::kFaithfulCarWidth +
                        column] = 1;
                }
            }
        }
        layers.shadow_visible = std::any_of(
            layers.shadow_pixels.begin(),
            layers.shadow_pixels.end(),
            [](uint8_t pixel) { return pixel != 0; });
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

    static uint16_t jump_pose(
        int16_t vertical_velocity, uint16_t height) {
        constexpr int16_t threshold = 355;
        if (vertical_velocity <= -threshold ||
            height < skyroads::kGameplayGround) {
            return 2;
        }
        if (vertical_velocity >= threshold) return 1;
        return 0;
    }

    static void set_native_billboard_positions(
        skyroads::FaithfulFrameResult& result,
        int screen_x, uint16_t screen_z,
        uint16_t shadow_height) {
        result.native_ship_x = static_cast<float>(
            screen_x - skyroads::kFaithfulMinX);
        result.native_ship_y = static_cast<float>(
            skyroads::kFaithfulMaxZ -
            static_cast<int>(screen_z));
        result.native_shadow_x = result.native_ship_x;
        result.native_shadow_y = result.native_ship_y +
            static_cast<float>(
                skyroads::kFaithfulCarHeight -
                skyroads::kFaithfulShadowZDifference +
                shadow_height);
    }

    static uint16_t turn_pose(uint16_t cross) {
        const int pixel =
            static_cast<int>(cross / 128u);
        const int raw = (pixel - 95) / 46;
        return static_cast<uint16_t>(
            std::clamp(raw, 0, 6));
    }

    bool inside_tunnel(
        const skyroads::GameplayState& state) const {
        const skyroads::CarInsideTunnelInput input{
            static_cast<uint16_t>(state.position.x),
            static_cast<uint16_t>(state.position.x >> 16),
            state.position.y,
            state.position.z,
        };
        return skyroads::car_inside_tunnel(
            input,
            [&](const skyroads::RoadCellResult& cell) {
                return skyroads::product_road_word(level_, cell);
            },
            [](uint16_t segment) {
                return skyroads::CarInsideTunnelClipBounds{
                    skyroads::kTargetTunnelProfile.minimum(segment),
                    skyroads::kTargetTunnelProfile.maximum(segment),
                };
            }).inside_tunnel;
    }

    uint16_t surface_height(
        const skyroads::GameplayState& state,
        uint16_t cross,
        bool car_is_inside) const {
        const skyroads::RoadCellResult cell =
            skyroads::road_cell_offset(
                static_cast<uint16_t>(state.position.x),
                static_cast<uint16_t>(state.position.x >> 16),
                cross);
        const uint16_t word =
            skyroads::product_road_word(level_, cell);
        const uint16_t kind =
            static_cast<uint16_t>((word >> 8) & 0x0Fu);
        if (kind != 0 && !car_is_inside) {
            if (kind == 1) return 0;
            return kind >= 4
                ? skyroads::kGameplayDoubleRoof
                : skyroads::kGameplayRoof;
        }
        return (word & 0x000Fu) != 0
            ? skyroads::kGameplayGround
            : 0;
    }

    std::size_t ship_frame(
        const skyroads::GameplayState& state,
        bool car_is_inside,
        uint16_t& screen_height) const {
        if (state.burning_time != 0) {
            const uint16_t explosion =
                static_cast<uint16_t>(
                    state.burning_time / 3u);
            if (explosion >= 14) {
                screen_height = 0;
                return 0;
            }
            return explosion;
        }
        constexpr std::array<uint16_t, 4> animation{{
            0, 1, 2, 1,
        }};
        const uint16_t turn = turn_pose(state.position.y);
        const uint16_t jump =
            car_is_inside
            ? 0
            : jump_pose(
                  state.vertical_velocity,
                  state.position.z);
        const uint16_t phase =
            state.crash == skyroads::CrashType::FuelOut
            ? 0
            : animation[
                  (state.clock / 2u) % animation.size()];
        return static_cast<std::size_t>(
            14u + 3u * (turn * 3u + jump) + phase);
    }

    void apply_snapshot_hud(
        skyroads::FaithfulFrameResult& result) {
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (!snapshot_hud_active_) return;
        const auto update = [&](
                                uint16_t& displayed,
                                uint16_t current,
                                const auto& paint) {
            const uint16_t low = std::min(displayed, current);
            const uint16_t high = std::max(displayed, current);
            const bool on = current > displayed;
            for (uint16_t division = low;
                 division < high; ++division) {
                paint(division, on);
            }
            displayed = current;
        };
        update(
            snapshot_speed_, result.speed_divisions,
            [&](std::size_t division, bool on) {
                visuals_->paint_speed(
                    snapshot_hud_frame_, division, on);
            });
        update(
            snapshot_oxygen_, result.oxygen_divisions,
            [&](std::size_t division, bool on) {
                visuals_->paint_oxygen(
                    snapshot_hud_frame_, division, on);
            });
        update(
            snapshot_fuel_, result.fuel_divisions,
            [&](std::size_t division, bool on) {
                visuals_->paint_fuel(
                    snapshot_hud_frame_, division, on);
            });
        const auto restore_masks = [&](
                                       const skyroads::HudSegmentArchive&
                                           archive) {
            for (const auto& segment : archive.segments) {
                for (std::size_t row = 0;
                     row < segment.height; ++row) {
                    for (std::size_t column = 0;
                         column < segment.width; ++column) {
                        if (segment.mask[
                                row * segment.width + column] == 0) {
                            continue;
                        }
                        const std::size_t destination =
                            static_cast<std::size_t>(
                                segment.destination_offset) +
                            row * skyroads::kFaithfulWidth + column;
                        result.pixels[destination] =
                            snapshot_hud_frame_[destination];
                    }
                }
            }
        };
        restore_masks(visuals_->speed());
        restore_masks(visuals_->oxygen());
        restore_masks(visuals_->fuel());
#else
        (void)result;
#endif
    }

    skyroads::FaithfulFrameResult render_state(
        const skyroads::GameplayState& state,
        bool sticky) {
        const bool car_is_inside = inside_tunnel(state);
        uint16_t display_height =
            static_cast<uint16_t>(
                state.position.z -
                (sticky ? uint16_t{128} : uint16_t{0}));
        uint16_t screen_height =
            static_cast<uint16_t>(display_height / 128u);
        const std::size_t car =
            ship_frame(state, car_is_inside, screen_height);
        constexpr std::array<int, 7> hotspots{{
            -1, -1, -1, 0, 1, 2, 4,
        }};
        const uint16_t turn = turn_pose(state.position.y);
        const int screen_x =
            static_cast<int>(state.position.y / 128u) +
            hotspots[turn];
        const uint16_t left =
            static_cast<uint16_t>(
                state.position.y - 7u * 128u);
        const uint16_t right =
            static_cast<uint16_t>(
                state.position.y + 7u * 128u);
        const uint16_t surface = std::max(
            surface_height(
                state, left, car_is_inside),
            surface_height(
                state, right, car_is_inside));
        const uint16_t shadow =
            state.burning_time != 0
            ? UINT16_C(0x7FFF)
            : static_cast<uint16_t>(
                  static_cast<uint16_t>(
                      state.position.z - surface) /
                  128u);

        skyroads::FaithfulFrameInput input;
        input.world = world_;
        input.road_palette = level_.palette;
        input.screen_x = static_cast<uint16_t>(
            std::clamp(screen_x, 0, 65535));
        input.road_phase = static_cast<uint16_t>(
            state.position.x / UINT32_C(0x2000));
        input.screen_z = screen_height;
        input.shadow_height = shadow;
        input.all_screen = false;
        input.road = {
            road_bytes_.data(), road_bytes_.size(), 0,
        };
        input.ship_frame = car;
        input.hud.forward_velocity =
            state.forward_velocity;
        input.hud.jump_velocity_adjustment =
            state.jump_velocity_adjustment;
        input.hud.oxygen = state.oxygen;
        input.hud.fuel = state.fuel;
        input.hud.track_position = state.position.x;
        input.hud.road_length =
            static_cast<uint16_t>(level_.rows.size());
        input.hud.gravity = level_.config.gravity;
        input.hud.current_jump_adjusted =
            state.current_jump_adjusted;
        input.hud.crash = state.crash;
        input.hud.clock = state.clock;
        skyroads::FaithfulFrameResult result =
            skyroads::render_faithful_frame_presented(
                *trek_, *visuals_, input, presentation_);
        set_native_billboard_positions(
            result, screen_x, screen_height, shadow);
        apply_snapshot_hud(result);
        skyroads::commit_faithful_presented_frame(
            presentation_, result.pixels);
        return result;
    }

    bool present(double alpha) {
        if (current_scene_ && previous_scene_) {
            return platform_->present_gameplay(
                frame_, palette_, mesh_,
                *previous_scene_, *current_scene_,
                *enhanced_raster_layers_, alpha);
        }
        platform_->present_indexed(frame_, palette_);
        return false;
    }

    ProductPlatform* platform_;
    GameplayBridgeState* bridge_;
    std::size_t playable_level_ = 0;
    std::size_t archive_index_ = 0;
    std::size_t world_ = 0;
    skyroads::DecodedRoadLevel level_{};
    const skyroads::TrekArchive* trek_ = nullptr;
    const skyroads::GameplayVisualAssets* visuals_ = nullptr;
    skyroads::GameplayConfig config_{};
    std::vector<uint8_t> road_bytes_;
    skyroads::IndexedFrame frame_{};
    skyroads::GameplayPalette palette_{};
    skyroads::GameplayPalette game_palette_{};
    skyroads::FaithfulVgaPresentationState presentation_{};
    std::unique_ptr<skyroads::ProductEnhancedRasterLayers>
        enhanced_raster_layers_;
    std::shared_ptr<const skyroads::DecodedLevelGeometry> geometry_;
    std::shared_ptr<const skyroads::ProductSceneMesh> mesh_;
    std::unique_ptr<skyroads::GameplaySceneBuilder> scene_builder_;
    std::optional<skyroads::GameplayScene> previous_scene_;
    std::optional<skyroads::GameplayScene> current_scene_;
    bool road_end_active_ = false;
    std::uint64_t completion_enhanced_presentations_ = 0;
    uint64_t road_end_base_ordinal_ = 0;
    std::uint64_t scene_tick_ = 0;
    std::size_t cold_gameplay_fade_ins_ = 0;
    uint16_t visible_page_ = 0;
    bool sticky_ = false;
    bool has_ship_position_ = false;
    float previous_ship_x_ = 0.0f;
    float previous_ship_y_ = 0.0f;
    float current_ship_x_ = 0.0f;
    float current_ship_y_ = 0.0f;
    float previous_shadow_x_ = 0.0f;
    float previous_shadow_y_ = 0.0f;
    float current_shadow_x_ = 0.0f;
    float current_shadow_y_ = 0.0f;
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
    bool snapshot_hud_pending_ = false;
    bool snapshot_hud_active_ = false;
    bool import_frame_pending_ = false;
    skyroads::IndexedFrame snapshot_hud_frame_{};
    uint16_t snapshot_speed_ = 0;
    uint16_t snapshot_oxygen_ = 0;
    uint16_t snapshot_fuel_ = 0;
#endif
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

    void set_demo_gating(skyroads::DemoGating gating,
                         std::vector<uint8_t> order_screen) {
        demo_ = std::move(gating);
        order_screen_bytes_ = std::move(order_screen);
    }

    int run() {
        if (options_.smoke_frames != 0) {
            return run_smoke();
        }
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (!options_.native_snapshot.empty() &&
            !resume_imported_flow_) {
            return run_snapshot();
        }
#endif
        const bool imported_flow_resume = resume_imported_flow_;
        resume_imported_flow_ = false;
        const bool direct_road = options_.start_road != 0;
        const bool restored_level_select =
            !imported_flow_resume &&
            (direct_road || platform_.cold_replay_level_select());
        const bool restored_main_menu =
            !imported_flow_resume &&
            platform_.cold_replay_main_menu();
        if (imported_flow_resume) {
            // run_snapshot has already restored PlayerGameplay and consumed
            // its native result through ProductFlow::finish_game().
        } else if (restored_level_select) {
            apply_effects(flow_.restore_level_select(
                direct_road
                    ? static_cast<uint16_t>(options_.start_road - 1u)
                    : platform_.replay_bootstrap_level()));
            if (direct_road) {
                // --road N starts the road at once, through the same
                // road-select confirm (and music choice) as the menu.
                skyroads::ProductTickInput confirm;
                confirm.command = skyroads::ProductFlowInput::Confirm;
                confirm.pressed = true;
                apply_effects(flow_.input(confirm, next_random()));
            }
        } else if (restored_main_menu) {
            apply_effects(flow_.restore_main_menu(
                platform_.replay_bootstrap_menu_cursor()));
        } else {
            apply_effects(flow_.start());
        }
        const bool restored_menu =
            restored_level_select || restored_main_menu;
        bool has_last_screen =
            imported_flow_resume ? false : restored_menu;
        skyroads::ProductFlowScreen last_screen =
            imported_flow_resume
            ? flow_.screen()
            : restored_level_select
            ? skyroads::ProductFlowScreen::LevelSelect
            : restored_main_menu
            ? skyroads::ProductFlowScreen::MainMenu
            : skyroads::ProductFlowScreen::Intro;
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
                if (options_.exit_after_game &&
                    (product_game_result(result) ==
                         skyroads::ProductGameResult::Abort ||
                     result.game.result.exit ==
                         skyroads::GameplaySessionExit::RoadCompleted)) {
                    // Launcher road / editor playtest: Esc or reaching the
                    // end returns to the caller; crashes retry the road as
                    // in the original game.
                    if (persistent_writes_enabled()) {
                        persistence_->save_config(flow_.config());
                    }
                    return 0;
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
                    if (platform_.cold_replay_active()) {
                        level_select_transition_ordinal_ =
                            platform_.cold_replay_input_ordinal();
                    }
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
    int run_snapshot() {
        const skyroads::ProductSnapshotFixture fixture =
            skyroads::load_product_snapshot_fixture(
                options_.native_snapshot);
        const skyroads::NativeImportState& state_import =
            fixture.import_state;
        platform_.set_import_frame_expectation(&fixture);
        const skyroads::ProductRunResult result =
            run_road(
                false,
                state_import.playable_level,
                options_.snapshot_frames != 0
                ? options_.snapshot_frames
                : std::numeric_limits<std::uint64_t>::max(),
                &state_import);
        platform_.set_import_frame_expectation(nullptr);
        std::cout
            << "SKYROADS_NATIVE_IMPORT_V3"
            << " level=" << (state_import.playable_level + 1u)
            << " source=" << fixture.source_memory_sha256
            << " oracle_frame=" << fixture.oracle_frame_sha256
            << " frames=" << result.displayed_frames
            << " ticks=" << result.simulation_ticks
            << " enhanced_requested="
            << static_cast<unsigned>(
                platform_.enhanced_presentation())
            << " enhanced_gameplay_presents="
            << platform_.enhanced_gameplay_presentations()
            << " completion_enhanced_presents="
            << video_.completion_enhanced_presentations()
            << std::endl;
        if (options_.snapshot_frames == 0) {
            // Preserve the native gameplay result, then enter the ordinary
            // clean ProductFlow return path.  This is the semantic handoff
            // the old snapshot launcher omitted, which made a replay appear
            // to stop at the level boundary.
            apply_effects(flow_.restore_player_gameplay(
                state_import.playable_level));
            apply_effects(flow_.finish_game(
                product_game_result(result)));
            level_select_game_return_pending_ =
                flow_.screen() ==
                skyroads::ProductFlowScreen::LevelSelect;
            resume_imported_flow_ = true;
            options_.native_snapshot.clear();
            return run();
        }
        return 0;
    }
#endif

    void show_level_select_game_return() {
        skyroads::ProductUiSurface surface =
            make_level_fade_surface(
                content_.ui(), flow_, 0, false);
        if (platform_.cold_replay_level_select()) {
            const uint64_t base =
                platform_.cold_replay_ordinal();
            for (std::size_t time = 1; time <= 36; ++time) {
                if (time % 6u == 5u) continue;
                const uint64_t target =
                    base + 1u + time - (time + 1u) / 6u;
                (void)wait_intro_replay_until(surface, target);
                surface = make_level_fade_surface(
                    content_.ui(), flow_, time, time == 36u);
                platform_.present_indexed(
                    surface.pixels, surface.palette);
            }
        } else {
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
        if (platform_.cold_replay_active()) {
            const uint64_t transition_ordinal =
                platform_.cold_replay_input_ordinal();
            if (platform_.cold_replay_level_select()) {
                // The natural selector snapshot carries a different 180 Hz
                // divider phase from the canonical cold boot. At 30 Hz the
                // 36 Hz fade exposes Time 1,3..7,9.. rather than 2..6,8...
                for (std::size_t time = 1; time <= 36; ++time) {
                    if (time % 6u == 2u) continue;
                    const uint64_t target =
                        transition_ordinal + time -
                        (time + 4u) / 6u;
                    (void)wait_intro_replay_until(surface, target);
                    surface = make_level_exit_surface(
                        content_.ui(), flow_, time);
                    platform_.present_indexed(
                        surface.pixels, surface.palette);
                }
                return;
            }
            for (std::size_t time = 2; time <= 36; ++time) {
                if (time % 6u == 1u) continue;
                const uint64_t target =
                    transition_ordinal + 1u + (time - 2u) -
                    (time - 1u) / 6u;
                (void)wait_intro_replay_until(surface, target);
                surface = make_level_exit_surface(
                    content_.ui(), flow_, time);
                platform_.present_indexed(
                    surface.pixels, surface.palette);
            }
        } else {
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
        if (platform_.cold_replay_active()) {
            if (!level_select_transition_ordinal_) {
                throw std::logic_error(
                    "level-select replay transition has no "
                    "trigger ordinal");
            }
            const uint64_t input_ordinal =
                *level_select_transition_ordinal_;
            (void)wait_intro_replay_until(
                surface, input_ordinal + 32u);
            surface = make_level_fade_surface(
                content_.ui(), flow_, 0, false);
            platform_.present_indexed(
                surface.pixels, surface.palette);
            for (std::size_t time = 1; time <= 36; ++time) {
                // Return remained held across the prior main-menu fade in
                // this replay. That shifts the 36 Hz selector fade by one
                // visible phase; the ordinary released-key path retains the
                // original Time 4,10,... suppression.
                if (main_menu_confirm_held_
                    ? time % 6u == 3u
                    : time % 6u == 4u) {
                    continue;
                }
                const uint64_t target =
                    input_ordinal + 33u + (time - 1u) -
                    (time + 2u) / 6u;
                (void)wait_intro_replay_until(surface, target);
                const bool cursor = time == 36u;
                surface = make_level_fade_surface(
                    content_.ui(), flow_, time, cursor);
                platform_.present_indexed(
                    surface.pixels, surface.palette);
            }
            level_select_transition_ordinal_.reset();
        } else {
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (std::getenv("SKYROADS_REPLAY_TRACE") != nullptr) {
            std::cerr << "main-exit palette=0x" << std::hex
                      << skyroads::product_palette_digest(
                             surface.palette)
                      << std::dec << '\n';
        }
#endif
        platform_.present_indexed(
            surface.pixels, surface.palette);
        if (platform_.cold_replay_active()) {
            const uint64_t transition_ordinal =
                platform_.cold_replay_input_ordinal();
            // Source xgetch returns while the key's held/released state is
            // still observable to the immediate fade loop. Preserve it so
            // replay timing is derived from the recorded input, not host
            // scheduling.
            const bool confirm_held = platform_.input().held(
                ProductAction::Confirm);
            main_menu_confirm_held_ = confirm_held;
            const std::size_t first_time = confirm_held ? 1u : 2u;
            for (std::size_t time = first_time;
                 time <= 36; ++time) {
                if (confirm_held
                    ? time % 6u == 5u
                    : time % 6u == 1u) {
                    continue;
                }
                const uint64_t target = confirm_held
                    ? transition_ordinal + time -
                        (time + 1u) / 6u
                    : transition_ordinal + 1u + (time - 2u) -
                        (time - 1u) / 6u;
                (void)wait_intro_replay_until(surface, target);
                surface = make_main_menu_exit_surface(
                    content_.ui(), content_.animation(),
                    flow_.main_menu_cursor(), time);
                platform_.present_indexed(
                    surface.pixels, surface.palette);
            }
        } else {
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
        if (platform_.cold_replay_active()) {
            // The skipped intro's flash settles at frame 251.  Loading the
            // menu then replaces the narrow fade-picture indices at 252
            // without changing RGB.
            const uint64_t logo_ordinal =
                platform_.cold_replay_input_ordinal() + 1u;
            skyroads::ProductUiSurface logo =
                make_main_menu_fade_surface(
                    content_.ui(), content_.animation(), 0);
            // Remove the fade picture again, leaving precisely the flash
            // composite and its live palette.
            logo = make_intro_animation_surface(
                content_.ui(), content_.animation());
            for (const auto& frame : content_.animation().frames) {
                skyroads::paint_intro_animation_frame(
                    logo.pixels.data(), logo.pixels.size(), frame);
            }
            skyroads::product_ui_draw_picture(
                logo, content_.ui().intro[1].pictures[0],
                50, true);
            install_ui_palette_band(
                logo, content_.ui().intro_palettes[2], 50);
            platform_.present_indexed(
                logo.pixels, logo.palette);
            (void)wait_intro_replay_until(
                logo, logo_ordinal + 1u);

            platform_.present_indexed(
                surface.pixels, surface.palette);
            for (std::size_t time = 1; time <= 50; ++time) {
                // 36 Hz fade_palette sampled at 30 Hz; Time values
                // 4,10,16,... occur wholly between outer frames.
                if (time % 6u == 4u) continue;
                const uint64_t target =
                    logo_ordinal + 2u + (time - 1u) -
                    (time + 2u) / 6u;
                (void)wait_intro_replay_until(surface, target);
                surface = make_main_menu_fade_surface(
                    content_.ui(), content_.animation(), time);
                platform_.present_indexed(
                    surface.pixels, surface.palette);
            }
        } else {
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

    bool wait_intro_replay_until(
        const skyroads::ProductUiSurface& surface,
        uint64_t target_ordinal) {
        while (!platform_.quitting() &&
               platform_.cold_replay_ordinal() < target_ordinal) {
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
            SDL_Delay(1);
        }
        platform_.pump_events();
        return platform_.input().consume_flow_input().pressed ||
            platform_.quitting();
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
        if (skipped && platform_.cold_replay_active()) {
            // A key observed inside intro.c:fade_palette first promotes the
            // DAC to its final palette and the target exposes that palette
            // for one further 30 Hz boundary before the main-menu setup
            // touches the indexed page.
            const uint64_t held_boundaries =
                platform_.consume_intro_fade_interruption() ? 2u : 1u;
            const uint64_t next =
                platform_.cold_replay_ordinal() + held_boundaries;
            (void)wait_intro_replay_until(surface, next);
        } else if (!skipped) {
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
            bool skipped = false;
            uint64_t replay_target_ordinal = 0;
            if (platform_.cold_replay_active()) {
                // ANIM is a recovered 18 Hz producer (FRAME_TIME=2 on the
                // 36 Hz Time counter), observed by the 30 Hz replay frame
                // driver.  ceil(index*30/18) gives the original 2,2,1
                // sequence of held outer frames.  The canonical cold-start
                // phase reaches the first animation paint at ordinal 91.
                replay_target_ordinal =
                    91u + (patch_frame_index * 5u + 2u) / 3u;
                skipped = wait_intro_replay_until(
                    surface, replay_target_ordinal);
            } else {
                skipped = wait_intro_ticks(surface, 2);
            }
            if (skipped) {
                return leave_intro(surface, true);
            }
            skyroads::paint_intro_animation_frame(
                surface.pixels.data(),
                surface.pixels.size(),
                animation_frame);
            platform_.set_overlay_base(
                surface.pixels, surface.palette);
            if (platform_.cold_replay_active()) {
                platform_.present_indexed(
                    surface.pixels, surface.palette);
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
                if (std::getenv("SKYROADS_REPLAY_TRACE") != nullptr &&
                    replay_target_ordinal >= 215u &&
                    replay_target_ordinal <= 230u) {
                    std::cerr
                        << "anim patch=" << patch_frame_index
                        << " target=" << replay_target_ordinal
                        << " index=0x" << std::hex
                        << skyroads::product_index_digest(
                               surface.pixels)
                        << std::dec << '\n';
                }
#endif
            }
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
            platform_.present_indexed(surface.pixels, surface.palette, false);
            SDL_Delay(16);
        }
        platform_.fade_indexed(surface, false, 18);
        platform_.input().clear_edges();
    }

    skyroads::ProductRunResult run_road(
        bool attract,
        std::size_t playable_level,
        std::uint64_t maximum_frames,
        bool show_level_only = false
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        , const skyroads::NativeImportState* state_import = nullptr
#endif
        ) {
        platform_.input().clear_edges();
        gameplay_audio_.begin_level();
        input_.set_demo_mode(attract);
        bridge_.has_state = false;
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        video_.set_import_presentation(state_import);
#endif
        skyroads::ProductRunRequest request;
        request.playable_level = playable_level;
        request.attract = attract;
        request.show_level_only = show_level_only;
        request.frame_cadence =
            platform_.cold_replay_active()
            ? skyroads::ProductFrameCadence::Forged30
            : platform_.extended().cadence;
        platform_.set_frame_cadence(request.frame_cadence);
        request.maximum_displayed_frames = maximum_frames;
        // sky2.c enables the original mid-air jump correction globally
        // before entering the product loop.  Leaving ProductRunRequest's
        // test-friendly default here disabled a real part of player motion.
        request.adjust_jumps =
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
            state_import != nullptr
            ? state_import->config.adjust_jumps
            :
#endif
            true;
        request.control_device =
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
            state_import != nullptr
            ? state_import->control_device
            :
#endif
            attract
            ? skyroads::GameplayControlDevice::Demo
            : gameplay_control_device();
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        request.import_state = state_import;
#endif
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
            && options_.oracle_replay_tape.empty()
            && options_.native_snapshot.empty()
#endif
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

        skyroads::ProductOuterFrameCadence smoke_cadence;
        smoke_cadence.set_mode(platform_.extended().cadence);
        std::uint64_t expected_attract_ticks = 0;
        for (std::uint64_t frame = 0;
             frame < attract_frames; ++frame) {
            expected_attract_ticks +=
                smoke_cadence.advance_outer_frame();
        }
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
    bool resume_imported_flow_ = false;
    std::optional<uint64_t> level_select_transition_ordinal_;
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
    if (target.profile != nullptr && target.profile->demo.active()) {
        std::vector<uint8_t> order;
        (void)target.provider->read(target.profile->demo.order_screen, order);
        application.set_demo_gating(target.profile->demo, std::move(order));
    }
    trace("application-constructed");
    return application.run();
}

// Live enhanced 3D view of a road in a canvas rectangle: the editor preview
// and the launcher road preview. World picture without the dashboard,
// filled to the frame; widescreen projection through the recovered lens.
class RoadPreview {
public:
    void set_level(const skyroads::ProductResources& resources,
                   std::size_t playable_level,
                   const skyroads::DecodedRoadLevel& level) {
        geometry_ = skyroads::DecodedLevelGeometry::decode(level, playable_level);
        mesh_ = skyroads::build_product_scene_mesh(geometry_);
        const std::size_t world = playable_level / 3u;
        palette_ = resources.visuals().palette(level.palette, world);
        builder_ = std::make_unique<skyroads::GameplaySceneBuilder>(
            geometry_, palette_, skyroads::product_gameplay_config(level, true));
        layers_ = std::make_unique<skyroads::ProductEnhancedRasterLayers>();
        layers_->background = resources.visuals().world_frame(world);
        layers_->background_fill = true;
        rows_ = level.rows.size();
    }

    bool ready() const { return mesh_ != nullptr; }
    std::size_t rows() const { return rows_; }

    // `row` in road rows (fractional), `lane` in 0..7 lanes (3.5 = centre).
    void present(ProductPlatform& platform, const skyroads::UiCanvas& canvas,
                 skyroads::UiRect r, double row, double lane) const {
        int w = 0;
        int h = 0;
        platform.window_pixel_size(w, h);
        skyroads::GameplayState state;
        state.position.x = static_cast<std::uint32_t>(std::max(0.0, row) * 65536.0);
        state.position.y = static_cast<std::uint16_t>(
            skyroads::kCrossOrigin * skyroads::kCrossUnit +
            std::clamp(lane, 0.0, 7.0) * skyroads::kCrossPerLane * skyroads::kCrossUnit);
        state.position.z = skyroads::kGameplayGround;
        const skyroads::GameplayScene scene =
            builder_->build(state, skyroads::GameplayPersistent{}, 0);
        const float sx = float(w) / float(canvas.width());
        const float sy = float(h) / float(canvas.height());
        platform.present_canvas_with_preview(
            canvas.pixels(), canvas.width(), canvas.height(),
            int(r.x * sx), int(h - (r.y + r.h) * sy), int(r.w * sx), int(r.h * sy),
            mesh_, scene, *layers_);
    }

private:
    std::shared_ptr<const skyroads::DecodedLevelGeometry> geometry_;
    std::shared_ptr<const skyroads::ProductSceneMesh> mesh_;
    std::unique_ptr<skyroads::GameplaySceneBuilder> builder_;
    std::unique_ptr<skyroads::ProductEnhancedRasterLayers> layers_;
    skyroads::GameplayPalette palette_{};
    std::size_t rows_ = 0;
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
                  const skyroads::LibraryEntry& entry)
        : options_(options), platform_(platform), settings_(settings),
          hooks_(hooks), store_(store), library_(library),
          entry_(entry) {
        base_provider_ = entry.provider;
        base_roads_ = base_provider_->read_required("ROADS.LZS");
        skyroads::ProviderAssetReader reader(base_provider_);
        resources_ = std::make_unique<skyroads::ProductResources>(
            skyroads::ProductResources::load(reader));
        roads_ = skyroads::decode_roads_archive(base_roads_);
        project_.manifest.name = entry.title + " (edited)";
        project_.manifest.base_edition =
            entry.report.profile ? entry.report.profile->id : "classic-en";
        project_.manifest.base_content_id =
            entry.campaign ? std::string() : entry.report.content_id;
        if (entry.campaign) {
            project_ = skyroads::CampaignProject::load(entry.source);
        }
        work_dir_ = store_.root() / "editor";
        std::filesystem::create_directories(work_dir_);
        open_road(1);
    }

    // Returns false if the application should quit.
    bool run() {
        platform_.set_ui_capture(true);
        platform_.set_window_title("Track editor - " + entry_.title);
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
            draw((SDL_GetTicksNS() - start) / 1e9);
            if (!options_.capture_frame.empty()) return false;
            SDL_Delay(16);
        }
    }

private:
    void open_road(std::size_t index) {
        if (view_) stash_current();
        index_ = std::clamp<std::size_t>(index, 1, roads_.size() - 1);
        const skyroads::RoadDocument& road = edited_.count(index_)
            ? edited_.at(index_) : roads_[index_];
        if (!road.present) {
            road_missing_ = true;
        }
        skyroads::EditorDocument document =
            skyroads::EditorDocument::from_archive_bytes(
                base_roads_, road.present ? index_ : 1, entry_.source);
        if (edited_.count(index_)) {
            document = skyroads::EditorDocument(edited_.at(index_));
        }
        document.protect_path(entry_.source);
        for (const auto& e : library_.entries()) {
            if (!e.source.empty()) document.protect_path(e.source);
        }
        if (!view_) {
            view_ = std::make_unique<skyroads::EditorView>(std::move(document));
            view_->set_preview_active(true);
        } else {
            view_->set_document(std::move(document));
        }
        view_->set_title(entry_.title + "  road " + std::to_string(index_) +
                         " of " + std::to_string(roads_.size() - 1));
        mesh_revision_ = ~std::uint64_t(0);
    }

    void stash_current() {
        if (view_ && view_->document().revision() != 0) {
            edited_[index_] = view_->document().road();
        }
    }

    std::vector<std::uint8_t> edited_archive(
        const skyroads::RoadDocument* override_road = nullptr) {
        stash_current();
        std::vector<skyroads::RoadDocument> roads = roads_;
        for (const auto& [i, road] : edited_) roads[i] = road;
        if (override_road != nullptr) roads[index_] = *override_road;
        return skyroads::build_roads_archive(roads);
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
        skyroads::EditorInput in;
        const SDL_Keymod mods = SDL_GetModState();
        in.shift = (mods & SDL_KMOD_SHIFT) != 0;
        in.ctrl = (mods & SDL_KMOD_CTRL) != 0;
        in.alt = (mods & SDL_KMOD_ALT) != 0;
        switch (e.kind) {
        case UiEvent::Kind::Key: {
            // Shell-level road switching: Alt+PageUp/PageDown.
            if (in.alt && (e.code == SDL_SCANCODE_PAGEUP || e.code == SDL_SCANCODE_PAGEDOWN)) {
                open_road(index_ + (e.code == SDL_SCANCODE_PAGEDOWN ? 1 : std::size_t(-1)));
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
        return perform(command);
    }

    bool perform(const skyroads::EditorCommand& command) {
        using C = skyroads::EditorCommand::Kind;
        try {
            switch (command.kind) {
            case C::None: return true;
            case C::Quit:
                if (dirty() && !quit_armed_) {
                    quit_armed_ = true;
                    view_->set_status("Unsaved changes - publish or save first, or quit again to discard", true);
                    return true;
                }
                return false;
            case C::Preview3D:
                view_->set_preview_active(!view_->preview_active());
                return true;
            case C::Save:
            case C::SaveAs: {
                if (command.kind == C::Save && !view_->document().save_path().empty() &&
                    !view_->document().is_protected(view_->document().save_path())) {
                    view_->document().save();
                } else {
                    char name[48];
                    std::snprintf(name, sizeof name, "ROAD%02zu.RO", index_);
                    view_->document().save_ro(work_dir_ / name);
                }
                view_->set_status("Saved " + view_->document().save_path().string());
                return true;
            }
            case C::ExportRoads: {
                const auto out = work_dir_ / "ROADS.LZS";
                const auto bytes = edited_archive();
                std::ofstream(out, std::ios::binary | std::ios::trunc)
                    .write(reinterpret_cast<const char*>(bytes.data()),
                           std::streamsize(bytes.size()));
                view_->set_status("Exported " + out.string() + " (" +
                                  std::to_string(bytes.size()) + " bytes)");
                return true;
            }
            case C::PublishCampaign: {
                stash_current();
                project_.roads.clear();
                for (std::size_t i = 1; i < roads_.size(); ++i) {
                    project_.add_road(edited_.count(i) ? edited_.at(i) : roads_[i]);
                }
                project_.renumber_files();
                project_.pack_roads_archive = true;
                if (library_.roots().empty()) throw std::runtime_error("no library folder");
                const auto root = store_.root() / "games";
                const auto path = project_.publish(
                    root, skyroads::CampaignProject::PackageKind::Directory,
                    base_roads_, true);
                published_ = true;
                view_->set_status("Published campaign to " + path.string());
                return true;
            }
            case C::Playtest:
                playtest(command.row);
                return !platform_.quitting();
            }
        } catch (const std::exception& error) {
            view_->set_status(error.what(), true);
        }
        return true;
    }

    bool dirty() const {
        return !published_ && (view_->document().dirty() || !edited_.empty());
    }

    void playtest(std::size_t from_row) {
        // The ship starts on row 3; a playtest from row R plays the road
        // from R-3 on, so the first controllable row is R.
        skyroads::RoadDocument road = view_->document().road();
        const std::size_t first = from_row > 3 ? from_row - 3 : 0;
        if (first > 0 && first < road.rows.size()) {
            road.rows.erase(road.rows.begin(), road.rows.begin() + std::ptrdiff_t(first));
        }
        auto memory = std::make_shared<skyroads::MemoryAssetProvider>("editor-playtest");
        memory->put("ROADS.LZS", edited_archive(&road));
        LaunchTarget target{
            std::make_shared<skyroads::OverlayAssetProvider>(base_provider_, memory),
            store_.root() / "editor" / "playtest",
            "Playtest",
            nullptr};
        std::filesystem::create_directories(target.data_dir);
        ProductOptions options = options_;
        options.start_road = index_;
        options.exit_after_game = true;
        options.playtest = true;
        options.capture_frame.clear();
        platform_.set_ui_capture(false);
        run_game_session(options, platform_, settings_, hooks_, store_.root(), target);
        platform_.set_ui_capture(true);
        platform_.set_window_title("Track editor - " + entry_.title);
        view_->set_status("Playtest finished (from row " + std::to_string(from_row) + ")");
    }

    void update_preview() {
        if (!view_->preview_active()) return;
        const auto& document = view_->document();
        if (mesh_revision_ != document.revision() || !preview_.ready()) {
            const skyroads::RoadDocument& road = document.road();
            skyroads::DecodedRoadLevel level;
            level.archive_index = index_;
            level.config = road.config;
            level.palette = road.palette;
            level.rows = road.rows;
            preview_.set_level(*resources_, index_ - 1, level);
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
        update_preview();
        if (view_->preview_active() && preview_.ready()) {
            preview_.present(platform_, canvas_, view_->preview_rect(),
                             double(view_->focus_row()), view_->focus_lane() * 7.0);
        } else {
            platform_.present_canvas(canvas_.pixels(), cw, ch);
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
    const skyroads::LibraryEntry& entry_;
    std::shared_ptr<const skyroads::AssetProvider> base_provider_;
    std::vector<std::uint8_t> base_roads_;
    std::unique_ptr<skyroads::ProductResources> resources_;
    std::vector<skyroads::RoadDocument> roads_;
    std::map<std::size_t, skyroads::RoadDocument> edited_;
    skyroads::CampaignProject project_;
    std::filesystem::path work_dir_;
    std::unique_ptr<skyroads::EditorView> view_;
    std::size_t index_ = 1;
    bool road_missing_ = false;
    bool quit_armed_ = false;
    bool published_ = false;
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
                {A::Back, K::Back}, {A::Jump, K::Confirm}};
            for (const auto& [action, kind] : semantic) {
                if (platform_.input().consume_pressed(action)) {
                    if (view_.filter_editing() &&
                        kind != K::Confirm && kind != K::Back) {
                        continue;
                    }
                    if (!dispatch({kind})) return 0;
                }
            }
            (void)platform_.input().consume_pressed(A::Overlay);
            draw((SDL_GetTicksNS() - start) / 1e9);
            if (!options_.capture_frame.empty()) {
                // The platform has captured the presented framebuffer
                // (canvas plus any GPU preview); one frame is enough.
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
            return {e.code == SDL_BUTTON_RIGHT ? K::Editor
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
            view_.set_status("library rescanned");
            return true;
        case C::Import:
            try {
                const auto dest = library_.import(command.path);
                refresh();
                view_.set_status("imported " + dest.filename().string());
            } catch (const std::exception& error) {
                view_.set_status(std::string("import failed: ") + error.what());
            }
            return true;
        case C::Edit:
            if (const skyroads::LibraryEntry* entry = library_.find(command.id);
                entry != nullptr && entry->report.playable()) {
                platform_.set_text_input(false);
                try {
                    EditorSession editor(options_, platform_, settings_, hooks_,
                                         store_, library_, *entry);
                    if (!editor.run()) return false;
                } catch (const std::exception& error) {
                    view_.set_status(std::string("editor: ") + error.what());
                }
                platform_.set_window_title("SkyRoads Definitive");
                platform_.set_ui_capture(true);
                refresh();
            }
            return true;
        case C::Launch:
            launch(command.id, command.road);
            return !platform_.quitting();
        case C::Settings:
            settings_open_ = true;
            settings_view_.set_title("SETTINGS");
            settings_view_.set_footer("ARROWS / CLICK change    ESC back");
            settings_view_.set_items(make_setting_items(
                settings_, platform_.extended(), platform_.display_refresh_hz()));
            return true;
        }
        return true;
    }

    void launch(const std::string& id, std::size_t road = 0) {
        const skyroads::LibraryEntry* entry = library_.find(id);
        if (entry == nullptr || !entry->report.playable()) return;
        platform_.set_ui_capture(false);
        platform_.set_text_input(false);
        try {
            LaunchTarget target{entry->provider,
                                store_.installation_dir(*entry),
                                entry->title, entry->report.profile};
            ProductOptions options = options_;
            options.start_road = road;
            // A road started from the launcher returns here when it ends.
            options.exit_after_game = road != 0;
            run_game_session(options, platform_, settings_, hooks_,
                             store_.root(), target);
            view_.set_status({});
        } catch (const std::exception& error) {
            view_.set_status(std::string("could not start: ") + error.what());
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
            for (std::size_t i = 0; i < roads.size(); ++i) {
                roads[i].present = archive.present(i + 1);
                roads[i].finished = config.road_completed[i];
                roads[i].attempts = stats.road(i).attempts;
                roads[i].completions = stats.road(i).completions;
                roads[i].best_ticks = stats.road(i).best_ticks;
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
        refresh_completion();
    }

    void refresh_completion() {
        std::vector<skyroads::LauncherCard> cards;
        for (const auto& e : library_.entries()) {
            skyroads::LauncherCard c;
            c.id = e.id;
            c.title = e.title;
            c.subtitle = e.subtitle;
            c.source = e.source_label();
            c.compatibility = skyroads::to_string(e.report.compatibility);
            c.campaign = e.campaign;
            c.playable = e.report.playable() && e.provider != nullptr;
            c.roads = e.report.road_count;
            if (e.report.profile) {
                c.language = e.report.profile->language;
                c.year = e.report.profile->year;
                for (const auto& l : e.report.profile->limitations) c.notes.push_back(l);
            }
            for (const auto& n : e.report.notes) c.notes.insert(c.notes.begin(), n);
            for (const auto& m : e.report.missing) c.notes.insert(c.notes.begin(), "missing " + m);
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
        const bool preview = !settings_open_ && view_.road_preview(preview_road, preview_rect) &&
                             update_road_preview(preview_road, t);
        if (settings_open_) {
            const int pw = std::min(canvas_.width() - 20, std::max(480, canvas_.width() * 60 / 100));
            const int ph = std::min(canvas_.height() - 20, std::max(400, canvas_.height() * 82 / 100));
            settings_area_ = {(canvas_.width() - pw) / 2, (canvas_.height() - ph) / 2, pw, ph};
            settings_view_.draw(canvas_, settings_area_, t, false);
        }
        if (preview) {
            // Slow fly-through from the start of the road, looping.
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
            auto& resources = resources_[entry->id];
            if (!resources) {
                skyroads::ProviderAssetReader reader(entry->provider);
                resources = std::make_unique<skyroads::ProductResources>(
                    skyroads::ProductResources::load(reader));
            }
            const auto level = resources->roads().decode(road);
            preview_.set_level(*resources, road - 1, level);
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
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
        if (!options.oracle_replay_tape.empty()) {
            settings = skyroads::ProductRuntimeSettings{};
        }
#endif
        SessionHooks hooks;
        ProductPlatform platform(
            options.hidden,
            options.smoke_frames != 0,
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
            options.oracle_replay_tape,
            options.replay_realtime,
#endif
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
        {
            ExtendedSettings extended = load_extended_settings(store.root() / "settings.json");
            if (options.timing_set) extended.cadence = options.frame_cadence;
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
                                  entry.report.profile};
        } else if (!options.game.empty() || options.smoke_frames != 0
#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY
                   || !options.oracle_replay_tape.empty() ||
                   !options.native_snapshot.empty()
#endif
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
                                      e.report.profile};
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
                                      entry->title, entry->report.profile};
            }
        }
        if (!options.edit_game.empty()) {
            library.scan();
            const skyroads::LibraryEntry* entry = library.find(options.edit_game);
            if (entry == nullptr || !entry->report.playable()) {
                throw std::runtime_error("no playable game matches --edit " + options.edit_game);
            }
            EditorSession editor(options, platform, settings, hooks, store, library, *entry);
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
