// Command-line options: what the command line can say, and nothing else.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace shell {

// Text is UTF-8 as given (paths are turned into paths where they are used).
struct ProductOptions {
    std::string asset_directory;         // --assets: one distribution (folder, ZIP, "zip!/folder")
    std::string game;                    // --game: library id, profile id or path
    std::vector<std::string> library_dirs;
    std::size_t start_road = 0;          // --road: 1..30, 0 = not given
    bool list_games = false;
    bool no_audio = false;
    bool force_enhanced = false;      // --enhanced / --faithful: display mode
    bool force_faithful = false;
    std::string capture_frame;
    std::uint64_t capture_after = 0;  // presents to skip before capturing
    int window_width = 0;             // --window-size: initial window size
    int window_height = 0;
    std::string replay_file;          // --replay: watch a .srrun
    double replay_at = -1.0;          // --replay-at SECONDS: open it paused there
    std::string edit_game;            // --edit: open the track editor directly
    std::string data_dir;             // --data: user data folder (settings, packs, records)
    bool version = false;             // --version: print the version and exit
    bool crt = false;                 // --crt: strong CRT effect
};

// Reads the command line. --help prints the usage and exits; an unknown
// option or a bad value throws std::invalid_argument or std::out_of_range.
ProductOptions parse_options(int argc, char** argv);

} // namespace shell
