// Campaign packages: a CAMPAIGN.JSON manifest (format skyroads-campaign/1),
// editor-format ROADxx.RO roads and an optional packed ROADS.LZS, stored
// as a directory or a ZIP. GameLibrary mounts such a package over its base
// edition (see editions/library.hpp).
#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "library.hpp"
#include "road_format.hpp"

namespace skyroads {

struct CampaignRoad {
    std::string file_name;  // flat DOS name inside the package, e.g. ROAD01.RO
    RoadDocument road;
};

class CampaignProject {
public:
    enum class PackageKind { Directory, Zip };

    CampaignManifest manifest;
    std::vector<CampaignRoad> roads;  // playable roads 1..N in order
    // Also write a ROADS.LZS packed over the base archive (lets the package
    // be copied straight into an original installation). Needs a base
    // archive when writing.
    bool pack_roads_archive = false;

    CampaignProject();

    // Loads a package (directory or .zip). Roads come from the manifest's
    // .RO list, or from the package ROADS.LZS (roads 1..N) when the list
    // is empty.
    static CampaignProject load(const std::filesystem::path& package);

    // Road list editing. File names are reassigned ROAD01.RO.. by
    // renumber_files(); add_road picks the next free one.
    std::size_t add_road(RoadDocument road);
    bool remove_road(std::size_t index);
    bool move_road(std::size_t from, std::size_t to);
    void renumber_files();

    // Manifest JSON: unknown keys of a loaded manifest are preserved.
    std::string manifest_json() const;

    // Every file of the package (CAMPAIGN.JSON first). `base_roads_archive`
    // is required when pack_roads_archive is set.
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> package_files(
        const std::vector<std::uint8_t>& base_roads_archive = {}) const;

    // Errors (cannot write) and warnings (original-DOS compatibility).
    std::vector<RoadIssue> validate(const std::vector<std::uint8_t>& base_roads_archive = {}) const;

    // Writes the package. A directory target must be empty or an existing
    // campaign package (other files in it are left alone); a ZIP target is
    // replaced. Refuses to write inside a game distribution.
    void write(const std::filesystem::path& target, PackageKind kind,
               const std::vector<std::uint8_t>& base_roads_archive = {}) const;

    // Writes the package into a library root directory as
    // <root>/<sanitized name>[.zip]; returns the written path. Refuses to
    // replace an existing package unless `replace` is set.
    std::filesystem::path publish(const std::filesystem::path& library_root, PackageKind kind,
                                  const std::vector<std::uint8_t>& base_roads_archive = {},
                                  bool replace = false) const;

    // File-system friendly package name derived from manifest.name.
    std::string package_name() const;
};

// Name of the n-th (1-based) road file: ROAD01.RO.
std::string campaign_road_file_name(std::size_t number);

} // namespace skyroads
