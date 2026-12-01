// Named view of one SkyRoads road cell word, as the original game and its
// stage editor (original/editor.c, STAGE_EDITOR=1) interpret it.
//
//   bits  0..3   C  slab (deck) colour 0..15; 0 = no deck. The deck colour
//                   also selects the surface effect (process_slab, 1010:1B49):
//                   2 sticky ("speed -"), 8 slippery, 9 supplies,
//                   10 speed boost ("speed +"), 12 burning.
//   bits  4..7   R  raised top ("roof") colour 0..15; 0 = default wall top
//                   (palette 61). When the ship rides on top of a block the
//                   game classifies `word >> 4`, so R is also the effect of
//                   the block top. convroad's norm_road clears R on tunnels.
//   bits  8..11  T  structure: 0 slab only, 1 tunnel, 2 wall, 3 arch,
//                   4 double wall, 5 double arch. 6..15 are not drawable
//                   (convroad strips them, the engine rejects them).
//   bits 12..15     unused; must be zero.
//
// Decoding is lossless: every 16-bit word, valid or not, survives
// decode_cell -> encode_cell unchanged.
#pragma once

#include <array>
#include <cstdint>
#include <string>

#include "road_format.hpp"

namespace skyroads {

enum class CellStructure : std::uint8_t {
    Slab = 0,
    Tunnel = 1,
    Wall = 2,
    Arch = 3,
    DoubleWall = 4,
    DoubleArch = 5,
};
inline constexpr std::size_t kCellStructureCount = 6;

enum class SurfaceEffect : std::uint8_t {
    Normal,    // plain road
    Sticky,    // 2: brake / "speed -" (editor key e)
    Slippery,  // 8: no steering grip (editor key r)
    Supplies,  // 9: refills fuel and oxygen (editor key q)
    SpeedUp,   // 10: "speed +" (editor key w)
    Burning,   // 12: destroys the ship (editor key t)
};

inline constexpr std::uint8_t kStickyColour = 2;
inline constexpr std::uint8_t kSlipperyColour = 8;
inline constexpr std::uint8_t kSuppliesColour = 9;
inline constexpr std::uint8_t kSpeedUpColour = 10;
inline constexpr std::uint8_t kBurningColour = 12;

// Stage palette layout produced by editor.c ray_trace().
inline constexpr std::uint8_t kSlabFrontBase = 15;  // C + 15
inline constexpr std::uint8_t kSlabRightBase = 30;  // C + 30
inline constexpr std::uint8_t kSlabLeftBase = 45;   // C + 45
inline constexpr std::uint8_t kWallColour = 61;     // default block top
inline constexpr std::uint8_t kWallFront = 62;
inline constexpr std::uint8_t kWallRight = 63;
inline constexpr std::uint8_t kWallLeft = 64;
inline constexpr std::uint8_t kWallInside = 65;
inline constexpr std::uint8_t kTunnelFront = 66;
inline constexpr std::uint8_t kTunnelInside = 67;
inline constexpr std::uint8_t kTunnelColour = 68;
inline constexpr std::uint8_t kTunnelSide2 = 69;
inline constexpr std::uint8_t kTunnelSide3 = 70;
inline constexpr std::uint8_t kTunnelSide4 = 71;
inline constexpr std::uint8_t kNoPaletteEntry = 0xFF;

struct RoadCellFields {
    std::uint8_t slab = 0;       // C
    std::uint8_t roof = 0;       // R
    std::uint8_t structure = 0;  // T (raw nibble, may be invalid)
    std::uint8_t unused = 0;     // bits 12..15 (raw, should be 0)

    bool has_slab() const { return slab != 0; }
    bool raised() const { return structure != 0; }
    bool structure_valid() const { return structure < kCellStructureCount; }
    CellStructure structure_type() const {
        return structure_valid() ? CellStructure(structure) : CellStructure::Slab;
    }
    bool empty() const { return slab == 0 && roof == 0 && structure == 0 && unused == 0; }
    bool operator==(const RoadCellFields& o) const {
        return slab == o.slab && roof == o.roof && structure == o.structure && unused == o.unused;
    }
};

inline constexpr RoadCellFields decode_cell(std::uint16_t word) {
    return {std::uint8_t(word & 0xFu), std::uint8_t((word >> 4) & 0xFu),
            std::uint8_t((word >> 8) & 0xFu), std::uint8_t((word >> 12) & 0xFu)};
}

inline constexpr std::uint16_t encode_cell(const RoadCellFields& f) {
    return std::uint16_t((f.slab & 0xFu) | ((f.roof & 0xFu) << 4) | ((f.structure & 0xFu) << 8) |
                         ((f.unused & 0xFu) << 12));
}

// A word the engine and convroad accept unchanged (no unused bits, T <= 5).
bool cell_word_valid(std::uint16_t word);
// The word convroad norm_road() would pack (tunnel roof cleared, T >= 6 dropped).
std::uint16_t normalized_cell(std::uint16_t word);

SurfaceEffect surface_effect(std::uint8_t colour_nibble);
// Effect when driving on the deck / on top of the structure.
inline SurfaceEffect deck_effect(std::uint16_t word) { return surface_effect(std::uint8_t(word & 0xFu)); }
inline SurfaceEffect top_effect(std::uint16_t word) { return surface_effect(std::uint8_t((word >> 4) & 0xFu)); }
// editor.c fixed_colors "\x2\x8\x9\xa\xc": special-surface colours whose
// palette entries the original editor does not let you edit.
bool is_special_colour(std::uint8_t colour_nibble);

// Height level of the structure top: 0 ground, 1 single (tunnel, wall,
// arch), 2 double; matches gameplay roof_for_type().
int structure_height(CellStructure s);
bool structure_is_open(CellStructure s);  // tunnel / arches: drivable through

// Palette indices the game draws each part of the cell with (faithful
// renderer and GPU scene material identities). kNoPaletteEntry = absent.
struct CellPaletteRoles {
    std::uint8_t deck = kNoPaletteEntry;        // deck top (C)
    std::uint8_t deck_front = kNoPaletteEntry;  // C + 15
    std::uint8_t deck_side = kNoPaletteEntry;   // C + 30 (right) / C + 45 (left)
    std::uint8_t top = kNoPaletteEntry;         // block top: R, or 61; tunnel 68
    std::uint8_t front = kNoPaletteEntry;       // 62 wall / 66 tunnel
    std::uint8_t side = kNoPaletteEntry;        // 63 wall / 69 tunnel
    std::uint8_t inside = kNoPaletteEntry;      // 65 wall arch / 67 tunnel
};
CellPaletteRoles cell_palette_roles(std::uint16_t word);

struct Rgb8 {
    std::uint8_t r = 0, g = 0, b = 0;
};
Rgb8 vga_to_rgb8(const VgaColor& c);
inline Rgb8 palette_rgb(const LevelPalette& p, std::uint8_t index) {
    return index < p.size() ? vga_to_rgb8(p[index]) : Rgb8{};
}

// The palette entry editor.c lets Ctrl/Alt+R/G/B edit for the cell under
// the cursor: 68 for tunnels, 61 for other structures, C for an ordinary
// deck, kNoPaletteEntry for special-surface colours.
std::uint8_t editable_palette_entry(std::uint16_t word);

// editor.c ray_trace(): derives the shaded entries 16..60, 62..67, 69..71
// from the base colours 1..15, 61 and 68 (integer factors 83/72/60 %,
// 96/82 % for tunnel sides).
void ray_trace_palette(LevelPalette& palette);
// Rederives only the entries shaded from `base` (1..15, 61 or 68); returns
// false when `base` is not a base colour.
bool derive_shades_from(LevelPalette& palette, std::uint8_t base);
bool is_base_palette_entry(std::uint8_t index);
// Name of what a palette entry colours ("slab 5 front", "wall top", ...).
std::string palette_entry_role(std::uint8_t index);

// ---- original editor key semantics (editor.c stage_editor default case) --
// Each mask matches the original's `&=`/`|=` sequence, followed by the
// "no structure -> no roof" rule (`if(!(*sptr & 0xf00)) *sptr &= 0xf`).
std::uint16_t editor_set_slab(std::uint16_t word, std::uint8_t colour);      // lowercase colour keys
std::uint16_t editor_set_roof(std::uint16_t word, std::uint8_t colour);      // uppercase colour keys
std::uint16_t editor_clear_roof(std::uint16_t word);                         // Shift+Space
std::uint16_t editor_set_structure(std::uint16_t word, CellStructure s);     // keys 1..6
std::uint16_t editor_finish(std::uint16_t word);                             // the trailing rule

// A paint brush: any subset of the three fields. Applied with the editor
// rules above (structure first, then slab, then roof).
struct CellBrush {
    bool set_slab = false;
    std::uint8_t slab = 0;
    bool set_roof = false;
    std::uint8_t roof = 0;
    bool set_structure = false;
    CellStructure structure = CellStructure::Slab;
    bool erase = false;  // whole word becomes 0 (overrides the rest)

    static CellBrush word(std::uint16_t w);  // sets all three fields from w
    std::uint16_t apply(std::uint16_t word) const;
    bool operator==(const CellBrush& o) const;
};

// ---- tool palette catalogues ------------------------------------------
struct StructureInfo {
    CellStructure type;
    const char* name;   // "tunnel"
    const char* label;  // as the original legend: "  tunnel", "  2*wall"
    char key;           // original editor key '1'..'6'
    const char* description;
};
const std::array<StructureInfo, kCellStructureCount>& structure_catalog();
const char* structure_name(std::uint8_t raw_structure);

struct SurfaceInfo {
    std::uint8_t colour;  // deck/roof nibble
    SurfaceEffect effect;
    const char* name;
    char key;  // original lowercase key
    const char* description;
};
const std::array<SurfaceInfo, 5>& special_surface_catalog();
const char* surface_effect_name(SurfaceEffect e);

// editor.c pcolorkeys / rcolorkeys: key for colour nibble 0..15.
char slab_colour_key(std::uint8_t colour);
char roof_colour_key(std::uint8_t colour);  // 0 = no printable key (original used CP437 0xFF)
// Inverse lookups; return -1 when the key is not a colour key.
int slab_colour_for_key(char key);
int roof_colour_for_key(char key);

// One-line human description of a cell word.
std::string describe_cell(std::uint16_t word);

} // namespace skyroads
