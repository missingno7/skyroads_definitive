// Where the player's data and games are on this system.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace shell {

// The folder for settings, packs and records (SDL's preference path).
std::filesystem::path user_data_root();

// Where the game library looks for games. `library_dirs` (--library), when
// given, are the only places. Otherwise: games/ beside the executable, in
// the current folder, on Android in the app's external storage, and in the
// user data folder `user_root` (the last two are created if missing).
std::vector<std::filesystem::path> default_library_roots(
    const std::vector<std::string>& library_dirs,
    const std::filesystem::path& user_root);

} // namespace shell
