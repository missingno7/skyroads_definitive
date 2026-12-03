// Deleting a pack: to the Recycle Bin where the system has one.
#pragma once

#include <filesystem>
#include <string>
#include <system_error>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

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
inline std::string move_to_trash(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return "it is no longer there";
#if defined(_WIN32)
    // SHFileOperation wants an absolute path ending in two NULs.
    std::wstring from = std::filesystem::absolute(path, ec).wstring();
    from.push_back(L'\0');
    from.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    if (SHFileOperationW(&op) != 0 || op.fAnyOperationsAborted) return "Windows could not move it to the Recycle Bin";
    return {};
#else
    std::filesystem::remove_all(path, ec);
    return ec ? ec.message() : std::string();
#endif
}

} // namespace shell
