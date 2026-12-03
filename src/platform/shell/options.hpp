// Command-line options and small helpers.
#pragma once

#include "common.hpp"

namespace shell {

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
    bool force_enhanced = false;      // --enhanced / --faithful: display mode
    bool force_faithful = false;
    std::string capture_frame;
    std::uint64_t capture_after = 0;  // presents to skip before capturing
    int window_width = 0;             // --window-size: initial window size
    int window_height = 0;
    bool playtest = false;            // editor playtest: no stats
    std::string replay_file;          // --replay: watch a .srrun
    double replay_at = -1.0;          // --replay-at SECONDS: open it paused there
    std::shared_ptr<const skyroads::RunRecord> replay;  // launcher: watch this run
    std::shared_ptr<const skyroads::RunRecord> ghost;   // launcher: race against this run
    std::shared_ptr<const skyroads::Pack> pack;          // play this pack (start_road: its map, 1-based)
    // The pack's backgrounds that aren't the base game's own worlds, by map id.
    std::map<std::string, skyroads::PictureArchive> pack_pictures;
    std::string edit_game;            // --edit: open the track editor directly
    std::string data_dir;             // --data: user data folder (settings, packs, records)
    bool version = false;             // --version: print the version and exit
    bool crt = false;                 // --crt: strong CRT effect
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
        << "\nWithout options, opens the game library.\n"
           "F1 opens the settings over a road or an original menu.\n"
           "\nLibrary options:\n"
           "  --library <dir|zip>   add a game library location (repeatable)\n"
           "  --list-games          print the discovered library and exit\n"
           "  --data <dir>          keep settings, packs and records in <dir>\n"
           "  --version             print the version and exit\n"
           "  --game <id|profile|path>  bypass the launcher and start that game\n"
           "  --road N              start road N directly (1..30)\n"
           "  --replay FILE         watch a recorded run (.srrun)\n"
           "  --replay-at SECONDS   open the replay paused at that moment\n"
           "  --assets <dir|zip>    play one distribution directly\n"
           "  --edit <id|profile|path>  open the track editor on that game\n"
           "  --enhanced | --faithful  display mode (3D or the original 320x200)\n"
           "  --crt                 strong CRT effect\n"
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
        if (option == "--version") {
            result.version = true;
            continue;
        }
        if (option == "--data" && index + 1 < argc) {
            result.data_dir = argv[++index];
            continue;
        }
        if (option == "--edit" && index + 1 < argc) {
            result.edit_game = argv[++index];
            continue;
        }
        if (option == "--crt") {
            result.crt = true;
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
        if (option == "--replay-at" && index + 1 < argc) {
            result.replay_at = std::stod(argv[++index]);
            if (!(result.replay_at >= 0.0)) throw std::out_of_range("--replay-at must be seconds >= 0");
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

} // namespace shell
