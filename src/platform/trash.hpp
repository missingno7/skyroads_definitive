// Deleting a pack: to the Recycle Bin where the system has one.
#pragma once

#include <filesystem>
#include <string>

namespace shell {

// Whether deleted files can be got back (the Recycle Bin).
inline constexpr bool kDeletesToTrash =
#if defined(_WIN32)
    true;
#else
    false;
#endif

// Moves a file or folder to the Recycle Bin (Windows), or deletes it.
// Returns an empty string, or what went wrong.
std::string move_to_trash(const std::filesystem::path& path);

} // namespace shell
