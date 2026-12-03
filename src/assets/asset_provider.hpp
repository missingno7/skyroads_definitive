// Unified read-only asset provider.
//
// Every gameplay, rendering, audio and editor system reads original data
// through an AssetProvider. Providers expose a flat namespace of DOS file
// names, matched case-insensitively on every platform. A provider never
// writes to the distribution it mounts and never falls back to another
// distribution: mixing editions is only possible through an explicit
// OverlayAssetProvider built from a campaign manifest.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "product_asset_reader.hpp"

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
    // Returns false if missing; throws on I/O or format errors.
    virtual bool read(const std::string& name,
                      std::vector<std::uint8_t>& out) const = 0;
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

// Lists the directory prefixes of a ZIP archive that directly contain
// files (e.g. {"", "SKYROADS/"}), for distribution discovery.
std::vector<std::string> zip_directory_prefixes(
    const std::filesystem::path& archive);

// Explicit layering: names present in `overlay` shadow `base`.
// Used only for campaign packages that declare a required base edition.
class OverlayAssetProvider final : public AssetProvider {
public:
    OverlayAssetProvider(std::shared_ptr<const AssetProvider> base,
                         std::shared_ptr<const AssetProvider> overlay);
    std::vector<AssetEntry> list() const override;
    bool read(const std::string& name,
              std::vector<std::uint8_t>& out) const override;
    std::string describe() const override;
    std::filesystem::path location() const override;

private:
    std::shared_ptr<const AssetProvider> base_;
    std::shared_ptr<const AssetProvider> overlay_;
};

// In-memory provider (editor playtests, tests, generated roads).
class MemoryAssetProvider final : public AssetProvider {
public:
    explicit MemoryAssetProvider(std::string label = "memory");
    void put(const std::string& name, std::vector<std::uint8_t> bytes);
    std::vector<AssetEntry> list() const override;
    bool read(const std::string& name,
              std::vector<std::uint8_t>& out) const override;
    std::string describe() const override { return label_; }
    std::filesystem::path location() const override { return {}; }

private:
    std::string label_;
    std::map<std::string, std::vector<std::uint8_t>> files_;
};

// A provider as the ProductAssetReader the game content loaders read from.
class ProviderAssetReader final : public ProductAssetReader {
public:
    explicit ProviderAssetReader(std::shared_ptr<const AssetProvider> provider)
        : provider_(std::move(provider)) {}
    std::vector<std::uint8_t> read_required(
        const std::string& logical_name) override {
        return provider_->read_required(logical_name);
    }
    bool read_optional(const std::string& logical_name,
                       std::vector<std::uint8_t>& output) override {
        return provider_->read(logical_name, output);
    }
    const AssetProvider& provider() const { return *provider_; }

private:
    std::shared_ptr<const AssetProvider> provider_;
};

// Writes a ZIP archive with stored (uncompressed) entries, replacing
// `archive` in one step (write_file_atomic). Used to export packs.
void write_zip_stored(
    const std::filesystem::path& archive,
    const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& files);

} // namespace skyroads
