// Whole-file reading and writing: the one way SkyRoads Definitive's own
// files (settings, statistics, replays, packs, exports, SKYROADS.CFG) reach
// the disk.
//
// - A write replaces the file in one step: the bytes go to a temporary
//   sibling ("<name>.tmp"), are flushed to the disk, and the temporary is
//   renamed over the file. When any step fails the file that was there is
//   left exactly as it was, the temporary is removed and the error says why.
// - A file that exists but cannot be read is an error, never "no file".
// - A file whose content is damaged is moved aside ("<name>.corrupt"), not
//   written over.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace skyroads {

// The whole file. Throws std::runtime_error naming the file when it cannot
// be opened or read.
std::vector<std::uint8_t> read_file(const std::filesystem::path& path);

// As read_file, but std::nullopt when there is no such file. Every other
// failure still throws.
std::optional<std::vector<std::uint8_t>> read_file_if_exists(const std::filesystem::path& path);

// Replaces `path` with these bytes (creating its folder), as described
// above. Throws std::runtime_error; the previous file, if any, is untouched.
void write_file_atomic(const std::filesystem::path& path, const std::uint8_t* data, std::size_t size);
inline void write_file_atomic(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    write_file_atomic(path, bytes.data(), bytes.size());
}
inline void write_file_atomic(const std::filesystem::path& path, std::string_view text) {
    write_file_atomic(path, reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
}

// A path's text as UTF-8. Empty for a name that has no Unicode text (a
// Windows file name may hold half a surrogate pair): such a file is one
// to skip, not a reason to stop.
std::string path_utf8(const std::filesystem::path& path) noexcept;
// The path a UTF-8 text names (std::filesystem::path(std::string) would
// take the text for the system's own encoding).
std::filesystem::path path_from_utf8(std::string_view text);

// Moves a damaged file out of the way to "<name>.corrupt" (replacing an
// earlier one), so that its content is kept and a fresh file can take its
// place. Returns the new path, or an empty path when it could not be moved
// (the file is then still where it was).
std::filesystem::path set_aside_corrupt(const std::filesystem::path& path);

} // namespace skyroads
