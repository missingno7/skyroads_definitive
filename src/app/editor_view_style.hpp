// The track editor's colours and small drawing helpers, shared by its
// desktop and touch layouts (editor_view.cpp, editor_view_touch.cpp).
#pragma once

#include <cstddef>
#include <string>

#include "road_cell_semantics.hpp"
#include "ui_canvas.hpp"

namespace skyroads::editor_style {

inline const Rgba kBgTop = rgb(0x05061a);
inline const Rgba kBgBottom = rgb(0x120a26);
inline const Rgba kPanel = rgb(0x11133a);
inline const Rgba kPanelEdge = rgb(0x2a2f7a);
inline const Rgba kHeader = rgb(0x1b1f55);
inline const Rgba kButton = rgb(0x1f2358);
inline const Rgba kButtonHot = rgb(0x2d3380);
inline const Rgba kAccent = rgb(0x3fd0ff);
inline const Rgba kAccent2 = rgb(0xff4fd8);
inline const Rgba kText = rgb(0xf2f2ff);
inline const Rgba kDim = rgb(0x9ea3d6);
inline const Rgba kFaint = rgb(0x5d6299);
inline const Rgba kWarn = rgb(0xffc24f);
inline const Rgba kBad = rgb(0xff5f5f);
inline const Rgba kGood = rgb(0x6fff9a);
inline const Rgba kGridBg = rgb(0x07081c);

inline constexpr int kZoomLevels[] = {3, 4, 6, 8, 10, 12, 16, 20, 24};
inline constexpr int kZoomCount = int(sizeof(kZoomLevels) / sizeof(kZoomLevels[0]));

// CP437 glyphs of the VGA font used for the surface overlay.
inline constexpr char kGlyphHole = char(0xFA);     // middle dot
inline constexpr char kGlyphOk = char(0xFB);       // check mark
inline constexpr char kGlyphSlippery = char(0xF7); // approximately equal

inline char effect_glyph(SurfaceEffect e) {
    switch (e) {
    case SurfaceEffect::Supplies: return '\x04';  // diamond
    case SurfaceEffect::SpeedUp: return '\x1E';   // up triangle
    case SurfaceEffect::Sticky: return '\x1F';    // down triangle
    case SurfaceEffect::Slippery: return kGlyphSlippery;
    case SurfaceEffect::Burning: return '\x0F';   // sun
    case SurfaceEffect::Normal: break;
    }
    return 0;
}

inline Rgba mix(Rgba a, Rgba b, int k) {  // k/255 of b
    return {std::uint8_t((a.r * (255 - k) + b.r * k) / 255), std::uint8_t((a.g * (255 - k) + b.g * k) / 255),
            std::uint8_t((a.b * (255 - k) + b.b * k) / 255), 255};
}

inline Rgba with_alpha(Rgba c, std::uint8_t a) {
    c.a = a;
    return c;
}

inline int luminance(Rgba c) { return (c.r * 30 + c.g * 59 + c.b * 11) / 100; }

inline const char* const kConfigNames[3] = {"Gravity", "Fuel", "Oxygen"};

// A fragment as a line of its own: its first letter in upper case.
inline std::string sentence(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = char(s[0] - 'a' + 'A');
    return s;
}

// "1 row", "12 rows".
inline std::string counted(std::size_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

} // namespace skyroads::editor_style
