#include "road_cell_semantics.hpp"

#include <cstring>

namespace skyroads {

namespace {
// editor.c: pcolorkeys[] = " aesdfghrqwjtkl;", rcolorkeys[] = "\xABAESDFGHRQWJTKL:".
constexpr char kSlabKeys[] = " aesdfghrqwjtkl;";
constexpr char kRoofKeys[] = "\0AESDFGHRQWJTKL:";

// editor.c shade factors, evaluated exactly as the macros do with C = 60.
constexpr unsigned kC = 60;
constexpr unsigned kSlabFront = (59269u + 407u * kC) / 1000u;   // 83
constexpr unsigned kSlabRight = (30680u + 693u * kC) / 1000u;   // 72
constexpr unsigned kSlabLeft = kC;                              // 60
constexpr unsigned kTunnelSide2f = (91820u + 82u * kC) / 1000u;  // 96
constexpr unsigned kTunnelSide3f = (56944u + 431u * kC) / 1000u; // 82
static_assert(kSlabFront == 83 && kSlabRight == 72 && kTunnelSide2f == 96 && kTunnelSide3f == 82,
              "editor.c shade factors");

void shade(LevelPalette& p, unsigned dest, unsigned src, unsigned factor) {
    p[dest].red = std::uint8_t(p[src].red * factor / 100u);
    p[dest].green = std::uint8_t(p[src].green * factor / 100u);
    p[dest].blue = std::uint8_t(p[src].blue * factor / 100u);
}

void shade_slab(LevelPalette& p, unsigned i) {
    shade(p, i + 15, i, kSlabFront);
    shade(p, i + 30, i, kSlabRight);
    shade(p, i + 45, i, kSlabLeft);
}
void shade_wall(LevelPalette& p) {
    shade(p, kWallFront, kWallColour, kSlabFront);
    shade(p, kWallRight, kWallColour, kSlabRight);
    shade(p, kWallLeft, kWallColour, kSlabLeft);
    shade(p, kWallInside, kWallColour, kC);
}
void shade_tunnel(LevelPalette& p) {
    shade(p, kTunnelInside, kTunnelColour, kC);
    shade(p, kTunnelFront, kTunnelColour, kSlabFront);
    shade(p, kTunnelSide2, kTunnelColour, kTunnelSide2f);
    shade(p, kTunnelSide3, kTunnelColour, kTunnelSide3f);
    shade(p, kTunnelSide4, kTunnelColour, kC);
}
} // namespace

bool cell_word_valid(std::uint16_t word) {
    return (word & 0xF000u) == 0 && ((word >> 8) & 0xFu) < kCellStructureCount;
}

std::uint16_t normalized_cell(std::uint16_t cell) {
    if ((cell & 0xF00u) == 0x100u) cell &= 0xF0Fu;
    if ((cell & 0xF00u) >= 0x600u) cell &= 0xFFu;
    return cell;
}

SurfaceEffect surface_effect(std::uint8_t c) {
    switch (c & 0xFu) {
    case kStickyColour: return SurfaceEffect::Sticky;
    case kSlipperyColour: return SurfaceEffect::Slippery;
    case kSuppliesColour: return SurfaceEffect::Supplies;
    case kSpeedUpColour: return SurfaceEffect::SpeedUp;
    case kBurningColour: return SurfaceEffect::Burning;
    default: return SurfaceEffect::Normal;
    }
}

bool is_special_colour(std::uint8_t c) { return surface_effect(c) != SurfaceEffect::Normal; }

int structure_height(CellStructure s) {
    switch (s) {
    case CellStructure::Slab: return 0;
    case CellStructure::DoubleWall:
    case CellStructure::DoubleArch: return 2;
    default: return 1;
    }
}

bool structure_is_open(CellStructure s) {
    return s == CellStructure::Tunnel || s == CellStructure::Arch || s == CellStructure::DoubleArch;
}

CellPaletteRoles cell_palette_roles(std::uint16_t word) {
    const RoadCellFields f = decode_cell(word);
    CellPaletteRoles r;
    if (f.slab != 0) {
        r.deck = f.slab;
        r.deck_front = std::uint8_t(f.slab + kSlabFrontBase);
        r.deck_side = std::uint8_t(f.slab + kSlabRightBase);
    }
    if (f.structure == 0 || !f.structure_valid()) return r;
    if (f.structure_type() == CellStructure::Tunnel) {
        r.top = kTunnelColour;
        r.front = kTunnelFront;
        r.side = kTunnelSide2;
        r.inside = kTunnelInside;
    } else {
        r.top = f.roof == 0 ? kWallColour : f.roof;
        r.front = kWallFront;
        r.side = kWallRight;
        if (structure_is_open(f.structure_type())) r.inside = kWallInside;
    }
    return r;
}

Rgb8 vga_to_rgb8(const VgaColor& c) {
    auto x = [](std::uint8_t v) { return std::uint8_t((v & 63u) * 255u / 63u); };
    return {x(c.red), x(c.green), x(c.blue)};
}

std::uint8_t editable_palette_entry(std::uint16_t w) {
    if ((w >> 8) == 1) return kTunnelColour;
    if (w & 0xF00u) return kWallColour;
    if (is_special_colour(std::uint8_t(w & 0xFu))) return kNoPaletteEntry;
    return std::uint8_t(w & 0xFu);
}

void ray_trace_palette(LevelPalette& p) {
    for (unsigned i = 1; i < 16; ++i) shade_slab(p, i);
    shade_wall(p);
    shade_tunnel(p);
}

bool is_base_palette_entry(std::uint8_t i) { return (i >= 1 && i <= 15) || i == kWallColour || i == kTunnelColour; }

bool derive_shades_from(LevelPalette& p, std::uint8_t base) {
    if (base >= 1 && base <= 15) shade_slab(p, base);
    else if (base == kWallColour) shade_wall(p);
    else if (base == kTunnelColour) shade_tunnel(p);
    else return false;
    return true;
}

std::string palette_entry_role(std::uint8_t i) {
    auto slab_name = [](unsigned c) {
        std::string s = "slab " + std::to_string(c);
        if (is_special_colour(std::uint8_t(c))) s += std::string(" (") + surface_effect_name(surface_effect(std::uint8_t(c))) + ")";
        return s;
    };
    if (i == 0) return "unused (no deck)";
    if (i <= 15) return slab_name(i);
    if (i <= 30) return slab_name(i - 15u) + " front";
    if (i <= 45) return slab_name(i - 30u) + " right side";
    if (i <= 60) return slab_name(i - 45u) + " left side";
    switch (i) {
    case kWallColour: return "block top (default roof)";
    case kWallFront: return "block front";
    case kWallRight: return "block right side";
    case kWallLeft: return "block left side";
    case kWallInside: return "arch inside";
    case kTunnelFront: return "tunnel front";
    case kTunnelInside: return "tunnel inside";
    case kTunnelColour: return "tunnel";
    case kTunnelSide2: return "tunnel side 2";
    case kTunnelSide3: return "tunnel side 3";
    case kTunnelSide4: return "tunnel side 4";
    default: return "unknown";
    }
}

std::uint16_t editor_finish(std::uint16_t w) {
    if (!(w & 0xF00u)) w &= 0xFu;
    return w;
}

std::uint16_t editor_set_slab(std::uint16_t w, std::uint8_t c) {
    w = std::uint16_t((w & 0xFF0u) | (c & 0xFu));
    return editor_finish(w);
}

std::uint16_t editor_set_roof(std::uint16_t w, std::uint8_t c) {
    w = std::uint16_t((w & 0xF0Fu) | ((c & 0xFu) << 4));
    return editor_finish(w);
}

std::uint16_t editor_clear_roof(std::uint16_t w) { return editor_finish(std::uint16_t(w & 0xF0Fu)); }

std::uint16_t editor_set_structure(std::uint16_t w, CellStructure s) {
    w = std::uint16_t((w & 0x0FFu) | (unsigned(s) << 8));
    return editor_finish(w);
}

CellBrush CellBrush::word(std::uint16_t w) {
    const RoadCellFields f = decode_cell(w);
    CellBrush b;
    b.set_slab = b.set_roof = b.set_structure = true;
    b.slab = f.slab;
    b.roof = f.roof;
    b.structure = f.structure_type();
    b.erase = w == 0;
    return b;
}

std::uint16_t CellBrush::apply(std::uint16_t w) const {
    if (erase) return 0;
    if (!set_slab && !set_roof && !set_structure) return w;
    if (set_structure) w = editor_set_structure(w, structure);
    if (set_slab) w = editor_set_slab(w, slab);
    if (set_roof) w = roof == 0 ? editor_clear_roof(w) : editor_set_roof(w, roof);
    return editor_finish(w);
}

bool CellBrush::operator==(const CellBrush& o) const {
    return set_slab == o.set_slab && slab == o.slab && set_roof == o.set_roof && roof == o.roof &&
           set_structure == o.set_structure && structure == o.structure && erase == o.erase;
}

const std::array<StructureInfo, kCellStructureCount>& structure_catalog() {
    static const std::array<StructureInfo, kCellStructureCount> k{{
        {CellStructure::Slab, "slab", "  slab", '1', "flat deck only"},
        {CellStructure::Tunnel, "tunnel", "  tunnel", '2', "tube: drive through or on top"},
        {CellStructure::Wall, "wall", "  wall", '3', "single-height solid block"},
        {CellStructure::Arch, "arch", "  arch", '4', "single-height block with an opening"},
        {CellStructure::DoubleWall, "2*wall", "  2*wall", '5', "double-height solid block"},
        {CellStructure::DoubleArch, "2*arch", "  2*arch", '6', "double-height block with an opening"},
    }};
    return k;
}

const char* structure_name(std::uint8_t raw) {
    return raw < kCellStructureCount ? structure_catalog()[raw].name : "invalid";
}

const std::array<SurfaceInfo, 5>& special_surface_catalog() {
    // Ordered as the original legend (editor.c:233-237).
    static const std::array<SurfaceInfo, 5> k{{
        {kSuppliesColour, SurfaceEffect::Supplies, "supplies", 'q', "refills fuel and oxygen"},
        {kSpeedUpColour, SurfaceEffect::SpeedUp, "speed +", 'w', "accelerates the ship"},
        {kStickyColour, SurfaceEffect::Sticky, "speed -", 'e', "sticky: brakes the ship"},
        {kSlipperyColour, SurfaceEffect::Slippery, "slippery", 'r', "steering has no grip"},
        {kBurningColour, SurfaceEffect::Burning, "burning", 't', "destroys the ship"},
    }};
    return k;
}

const char* surface_effect_name(SurfaceEffect e) {
    switch (e) {
    case SurfaceEffect::Normal: return "normal";
    case SurfaceEffect::Sticky: return "speed -";
    case SurfaceEffect::Slippery: return "slippery";
    case SurfaceEffect::Supplies: return "supplies";
    case SurfaceEffect::SpeedUp: return "speed +";
    case SurfaceEffect::Burning: return "burning";
    }
    return "?";
}

char slab_colour_key(std::uint8_t c) { return kSlabKeys[c & 0xFu]; }
char roof_colour_key(std::uint8_t c) { return (c & 0xFu) == 0 ? '\0' : kRoofKeys[c & 0xFu]; }

int slab_colour_for_key(char key) {
    for (int i = 0; i < 16; ++i) {
        if (kSlabKeys[i] == key) return i;
    }
    return -1;
}

int roof_colour_for_key(char key) {
    if (key == '\0') return -1;
    for (int i = 1; i < 16; ++i) {
        if (kRoofKeys[i] == key) return i;
    }
    return -1;
}

std::string describe_cell(std::uint16_t w) {
    if (w == 0) return "empty (hole)";
    const RoadCellFields f = decode_cell(w);
    std::string s;
    if (f.slab) {
        s = "slab " + std::to_string(f.slab);
        if (is_special_colour(f.slab)) s += std::string(" ") + surface_effect_name(surface_effect(f.slab));
    } else {
        s = "no deck";
    }
    if (f.structure) {
        s += std::string(", ") + structure_name(f.structure);
        if (f.structure_valid() && f.structure_type() != CellStructure::Tunnel) {
            s += f.roof ? ", top " + std::to_string(f.roof) : std::string(", top default");
            if (is_special_colour(f.roof)) s += std::string(" ") + surface_effect_name(surface_effect(f.roof));
        }
    }
    if (!cell_word_valid(w)) s += " [invalid]";
    return s;
}

} // namespace skyroads
