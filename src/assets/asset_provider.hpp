// Unified read-only asset provider.
//
// Every gameplay, rendering, audio and editor system reads original data
// through an AssetProvider. Providers expose a flat namespace of DOS file
// names, matched case-insensitively on every platform. A provider never
// writes to the distribution it mounts and never falls back to another
// distribution.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace skyroads {

// Uppercases ASCII and validates a flat DOS-style logical name.
std::string normalize_asset_name(const std::string& name);

struct AssetEntry {
    std::string name;   // normalized (uppercase) logical name
    std::uint64_t size = 0;
};

class AssetProvider {
public:
    virtual ~AssetProvider() = default;

    // All files in the mounted root, sorted by normalized name.
    virtual std::vector<AssetEntry> list() const = 0;
    virtual bool exists(const std::string& name) const;
    // Returns false (and clears `out`) if missing; throws on I/O or format
    // errors.
    virtual bool read(const std::string& name,
                      std::vector<std::uint8_t>& out) const = 0;
    // Throws std::runtime_error naming the file and the provider if missing.
    std::vector<std::uint8_t> read_required(const std::string& name) const;

    // Human-readable origin ("dir:..." or "zip:...!/prefix").
    virtual std::string describe() const = 0;
    // Filesystem location backing this provider (directory or archive).
    virtual std::filesystem::path location() const = 0;
};

// Mounts a directory. Subdirectories are not part of the namespace.
std::unique_ptr<AssetProvider> open_directory_provider(
    const std::filesystem::path& directory);

// Mounts the files in a ZIP archive below `prefix` (forward-slash path,
// empty for the archive root). Stored and deflated entries are supported.
std::unique_ptr<AssetProvider> open_zip_provider(
    const std::filesystem::path& archive, const std::string& prefix = {});

// An archive larger than this is not read at all, and an entry declaring
// more than this is refused: a game is about a megabyte, a pack with
// pictures a few.
inline constexpr std::uintmax_t kZipMaxArchiveBytes = 256u * 1024u * 1024u;
inline constexpr std::uint32_t kZipMaxEntryBytes = 64u * 1024u * 1024u;

// One folder of a ZIP archive that directly holds files, mounted.
struct ZipFolder {
    std::string prefix;  // '/'-terminated, or empty for the archive root
    std::shared_ptr<const AssetProvider> provider;
};
// Every such folder of an archive. The archive is read once and shared by
// the providers.
std::vector<ZipFolder> open_zip_folders(const std::filesystem::path& archive);

// Lists the directory prefixes of a ZIP archive that directly contain
// files (e.g. {"", "SKYROADS/"}), for distribution discovery.
std::vector<std::string> zip_directory_prefixes(
    const std::filesystem::path& archive);

// Writes a ZIP archive with stored (uncompressed) entries, replacing
// `archive` in one step (write_file_atomic). Used to export packs.
void write_zip_stored(
    const std::filesystem::path& archive,
    const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& files);

} // namespace skyroads
