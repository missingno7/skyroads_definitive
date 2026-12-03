# Third-party software in SkyRoads Definitive

SkyRoads Definitive ships with the following libraries. Their licence texts
are in the `licenses/` folder of a release.

| component | files in a release | licence |
|---|---|---|
| SDL 3.4.10 (Simple DirectMedia Layer) | `SDL3.dll` | zlib licence (`licenses/SDL3.txt`) |
| ANGLE (OpenGL ES on Direct3D), MSYS2 build 2.1.r25748 | `libEGL.dll`, `libGLESv2.dll` | BSD 3-clause (`licenses/ANGLE.txt`) |
| GCC runtime libraries (used by the ANGLE build) | `libstdc++-6.dll`, `libgcc_s_seh-1.dll` | GPL 3 with the GCC Runtime Library Exception (`licenses/gcc-runtime/`) |
| winpthreads (MinGW-w64) | `libwinpthread-1.dll` | MIT and BSD-style (`licenses/winpthread.txt`) |
| zlib 1.3.2 (used by the ANGLE build) | `zlib1.dll` | zlib licence (`licenses/zlib.txt`) |
| Nuked OPL3 1.8, by Nuke.YKT | `nuked-opl3.dll` | GNU LGPL 2.1 or later (`licenses/nuked-opl3/`) |
| VGA 8x8 font (SeaBIOS `vgafonts.c`, from Joseph Gil's fntcol16) | built into `skyroads.exe` | public domain |

The table is the Windows release. The Linux release contains SDL
(`libSDL3.so.0`, the same version, built from its source), Nuked OPL3
(`libnuked-opl3.so`) and the font; it uses the system's OpenGL ES and C
library, and none of the other libraries above.

## Nuked OPL3 (LGPL)

The OPL3 emulator that plays the music is a separate library,
`nuked-opl3.dll` (`libnuked-opl3.so` on Linux and in the Android app), so you may replace it with your own build of Nuked OPL3
(any version with the same `OPL3_*` functions). Its complete, unmodified
source (`opl3.c`, `opl3.h`) and the licence text are in
`licenses/nuked-opl3/`; the upstream project is
<https://github.com/nukeykt/Nuked-OPL3>.

## SkyRoads itself

SkyRoads is copyright Bluemoon Interactive. SkyRoads Definitive is an
unofficial fan port and contains no SkyRoads game data: it plays the copy of
SkyRoads you point it at, which stays as it is. Bluemoon's official freeware
release is at <http://www.bluemoon.ee/history/skyroads/>.

The terms of SkyRoads Definitive itself are in `LICENSE` (`LICENSE.txt` in a
release): the MIT License for what was written for it, and no licence on the
parts that reproduce the original game.
