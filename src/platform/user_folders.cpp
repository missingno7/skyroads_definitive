#include "user_folders.hpp"

#include <SDL3/SDL.h>

#include <system_error>

#include "file_io.hpp"
#include "sdl_runtime.hpp"

namespace shell {

std::filesystem::path user_data_root() {
    char* path = SDL_GetPrefPath("SkyRoadsDefinitive", "SkyRoads");
    if (path == nullptr) {
        fail_sdl("SDL_GetPrefPath");
    }
    // SDL gives UTF-8, whatever the encoding of the system.
    std::filesystem::path root = skyroads::path_from_utf8(path);
    SDL_free(path);
    return root;
}

std::vector<std::filesystem::path> default_library_roots(
    const std::vector<std::string>& library_dirs,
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
    for (const auto& dir : library_dirs) add(skyroads::path_from_utf8(dir));
    if (!library_dirs.empty()) return roots;
    if (const char* base = SDL_GetBasePath()) {
        add(skyroads::path_from_utf8(base) / "games");
    }
    add(std::filesystem::current_path() / "games");
#if defined(__ANDROID__)
    // App-specific external storage is user-reachable over USB/file managers
    // without extra permissions: Android/data/<app id>/files/games.
    if (const char* external = SDL_GetAndroidExternalStoragePath()) {
        std::error_code ec_android;
        std::filesystem::create_directories(
            skyroads::path_from_utf8(external) / "games", ec_android);
        add(skyroads::path_from_utf8(external) / "games");
    }
#endif
    const auto user_games = user_root / "games";
    std::error_code ec;
    std::filesystem::create_directories(user_games, ec);
    add(user_games);
    return roots;
}

} // namespace shell
