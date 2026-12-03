# VGA BIOS 8x8 font

`vga_rom_8x8.h` contains the complete 256-glyph 8x8 VGA BIOS font. SkyRoads
Definitive draws the text of its own screens with it: the launcher, the
settings, the menus over a road and the track editor
(`src/app/ui_canvas.cpp`, the only file that includes it).

The bytes were mechanically extracted from the `vgafont8` table in SeaBIOS:

- source: <https://github.com/coreboot/seabios/blob/f93d9a49f7f1e6a90d1831fc415424d38681ea4e/vgasrc/vgafonts.c>
- source-file SHA-256:
  `A992A54DBC051BE8B03067BECB88E9F2FDE580E8BA6B65797A3A069C96A96D81`

SeaBIOS states that the individual fonts from Joseph Gil's `fntcol16.zip`
package are public domain. The table stays in original byte-code order, one
glyph per character code from `0x00` through `0xFF`, and its rows are
MSB-first. No glyph is synthesized or special cased.
