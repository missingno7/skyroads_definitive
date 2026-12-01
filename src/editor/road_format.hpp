// Original SkyRoads road formats.
//
//  .RO      editor road file (original/editor.c, tools/road-converter):
//           u16 gravity, u16 fuel, u16 oxygen, 72 x VGA RGB (6-bit),
//           then rows of 7 little-endian u16 cells.
//  ROADS.LZS packed archive (convroad.c): u16 {offset, decoded length}
//           directory, then per road: 6-byte config, 216-byte palette,
//           3 LZS width bytes and an LZS bitstream of the cell rows.
//
// Round trips are defined on decoded semantics; compressed bytes may
// differ from the original packer where several encodings are valid.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "lzs_decoder.hpp"
#include "roads_archive.hpp"

namespace skyroads {

inline constexpr std::size_t kOriginalMaxRoadRows = 500;  // convroad Road_Dat[500*7]
inline constexpr LzsWidths kRoadPackWidths{5, 8, 10};     // pack_lzss(...,5,8,10)

struct RoadDocument {
    LevelConfig config;
    LevelPalette palette{};
    std::vector<RoadRow> rows;
    std::string name;  // optional, not part of the original formats
    // Demo archives leave roads out (directory offset 0); such a document
    // has no rows and is written back as an absent entry.
    bool present = true;

    bool operator==(const RoadDocument& o) const;
};

RoadDocument parse_ro(const std::vector<std::uint8_t>& bytes);
std::vector<std::uint8_t> write_ro(const RoadDocument& road);

RoadDocument road_from_decoded(const DecodedRoadLevel& level);

// convroad.c norm_road(): clears editor-only bits before packing.
void normalize_road_cells(RoadDocument& road);

struct RoadIssue {
    enum class Severity { Error, Warning } severity;
    std::string message;
    std::size_t row = 0;
    std::size_t lane = 0;
};
// Errors make a road unplayable in this engine; warnings mark constructs
// the original DOS game cannot load (e.g. more rows than its buffer).
std::vector<RoadIssue> validate_road(const RoadDocument& road);

// LZS encoder producing a stream decode_lzs_block() accepts with
// canonical zero padding.
std::vector<std::uint8_t> encode_lzs(const std::vector<std::uint8_t>& input, LzsWidths widths);

// Builds a complete archive. roads[0] is the attract/demo road; the
// original game expects 31 entries.
std::vector<std::uint8_t> build_roads_archive(const std::vector<RoadDocument>& roads);

// Decodes every road of an archive (index 0 = attract road).
std::vector<RoadDocument> decode_roads_archive(const std::vector<std::uint8_t>& bytes);

// Replaces playable roads 1..N of `base_archive` with `playable`, keeping
// the base attract road and any remaining base roads.
std::vector<std::uint8_t> build_roads_archive_from(
    const std::vector<std::uint8_t>& base_archive,
    const std::vector<RoadDocument>& playable);

} // namespace skyroads
