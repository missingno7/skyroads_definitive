# VGA BIOS 8x8 font

`vga_rom_8x8.h` contains the complete 256-glyph table that replaces the two
BIOS pointers obtained by the original `sky2.c` through
`INT 10h, AX=1130h, BH=3/4`.

The bytes were mechanically extracted from the `vgafont8` table in SeaBIOS:

- source: <https://github.com/coreboot/seabios/blob/f93d9a49f7f1e6a90d1831fc415424d38681ea4e/vgasrc/vgafonts.c>
- source-file SHA-256:
  `A992A54DBC051BE8B03067BECB88E9F2FDE580E8BA6B65797A3A069C96A96D81`

SeaBIOS states that the individual fonts from Joseph Gil's `fntcol16.zip`
package are public domain. The table stays in original byte-code order and
its rows are MSB-first, exactly as `original/miscasm.asm:putv_char` consumes
the BIOS data. The adapter therefore uses one table-driven path for every
character from `0x00` through `0xFF`; no glyph is synthesized or special
cased.

No menu art or game text has been redesigned.
