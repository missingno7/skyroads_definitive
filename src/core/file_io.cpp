#include "file_io.hpp"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <system_error>
#include <thread>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace skyroads {

namespace {

std::FILE* open_file(const std::filesystem::path& path, bool write) {
#if defined(_WIN32)
    return _wfopen(path.c_str(), write ? L"wb" : L"rb");
#else
    return std::fopen(path.c_str(), write ? "wb" : "rb");
#endif
}

// Asks the system to put the file's bytes on the disk, so that the rename
// that follows never leaves a file whose content is still in a cache.
bool flush_to_disk(std::FILE* file) {
    if (std::fflush(file) != 0) return false;
#if defined(_WIN32)
    return _commit(_fileno(file)) == 0;
#else
    return fsync(fileno(file)) == 0;
#endif
}

std::runtime_error failure(const char* action, const std::filesystem::path& path, const std::string& reason) {
    return std::runtime_error(std::string(action) + " " + path.string() + (reason.empty() ? "" : ": " + reason));
}

// Renames over an existing file. On Windows another program (a virus
// scanner, an indexer) may hold the file open for a moment: a few short
// retries, then the error.
std::error_code replace_file(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code ec;
    for (int attempt = 0;; ++attempt) {
        std::filesystem::rename(from, to, ec);
#if defined(_WIN32)
        if (ec && attempt < 4) {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
            continue;
        }
#else
        (void)attempt;
#endif
        return ec;
    }
}

} // namespace

std::vector<std::uint8_t> read_file(const std::filesystem::path& path) {
    std::FILE* file = open_file(path, false);
    if (file == nullptr) throw failure("cannot open", path, std::strerror(errno));
    std::vector<std::uint8_t> bytes;
    std::error_code ec;
    if (const auto size = std::filesystem::file_size(path, ec); !ec) bytes.reserve(std::size_t(size));
    std::uint8_t block[65536];
    std::size_t n = 0;
    while ((n = std::fread(block, 1, sizeof block, file)) > 0) bytes.insert(bytes.end(), block, block + n);
    const bool failed = std::ferror(file) != 0;
    std::fclose(file);
    if (failed) throw failure("cannot read", path, {});
    return bytes;
}

std::optional<std::vector<std::uint8_t>> read_file_if_exists(const std::filesystem::path& path) {
    std::error_code ec;
    if (std::filesystem::status(path, ec).type() == std::filesystem::file_type::not_found) return std::nullopt;
    return read_file(path);
}

void write_file_atomic(const std::filesystem::path& path, const std::uint8_t* data, std::size_t size) {
    std::error_code ec;
    // A folder that cannot be made shows as the temporary that cannot be.
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path temporary = path;
    temporary += ".tmp";

    std::FILE* file = open_file(temporary, true);
    if (file == nullptr) throw failure("cannot write", path, std::strerror(errno));
    bool written = size == 0 || std::fwrite(data, 1, size, file) == size;
    written = written && flush_to_disk(file);
    const std::string reason = written ? std::string() : std::strerror(errno);
    const bool closed = std::fclose(file) == 0;
    if (!written || !closed) {
        std::filesystem::remove(temporary, ec);
        throw failure("cannot write", path, written ? std::string("the file could not be closed") : reason);
    }

    if (const std::error_code replaced = replace_file(temporary, path)) {
        std::filesystem::remove(temporary, ec);
        throw failure("cannot replace", path, replaced.message());
    }
}

std::string path_utf8(const std::filesystem::path& path) noexcept {
    try {
        return path.u8string();
    } catch (const std::exception&) {
        return {};
    }
}

std::filesystem::path path_from_utf8(std::string_view text) { return std::filesystem::u8path(text); }

std::filesystem::path set_aside_corrupt(const std::filesystem::path& path) {
    std::filesystem::path aside = path;
    aside += ".corrupt";
    return replace_file(path, aside) ? std::filesystem::path() : aside;
}

} // namespace skyroads
