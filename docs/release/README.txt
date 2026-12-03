SkyRoads Definitive @VERSION@
============================

A native port of SkyRoads (Bluemoon Interactive, 1993) for today's PCs: the
original game as it played, in its own 320x200 picture or in a smooth 3D
view at any size, with replays, ghosts, a track editor and map packs.

It is an unofficial fan port, not affiliated with Bluemoon Interactive, and
it contains no SkyRoads game data. You need your own copy of SkyRoads.
Bluemoon offers the game as freeware at
  http://www.bluemoon.ee/history/skyroads/


Getting started
---------------
1. Unpack this folder anywhere (it needs no installation).
2. Start skyroads.exe.
3. Show it your SkyRoads: drop the game's folder or its ZIP onto the window,
   or copy it into the games folder the empty library names. Your copy is
   only read, never changed.

Editions found so far include the 1993 and 1994 releases (English, French,
German), the Xmas Special, the shareware and Sony demos, and the Cosmonaut 2
beta.


Controls
--------
  Arrow keys        steer, speed up, slow down
  Space             jump
  Esc               pause menu (on a road), back (in menus)
  F1 or S           settings
  Alt+Enter or F11  window / fullscreen
  A gamepad works too.

In the library, on a road or a map:
  Enter             play it
  R                 watch its best replay
  M or right-click  its options: all its replays, copy to a pack, ...
  E                 edit the map (in one of your packs), or copy the road
                    into a pack (in a game)
The keys that work on a page are listed along its bottom edge.


Where your things are kept
--------------------------
Settings, records, replays, your map packs and a log are kept in
  %APPDATA%\SkyRoadsDefinitive\SkyRoads
The log (skyroads.log, and skyroads.old.log for the run before) is the
first thing to send with a bug report.


Settings worth knowing
----------------------
  Display mode   the original 320x200 picture, or the 3D view (default)
  Widescreen     the 3D view fills a wide screen
  CRT effect     scanlines like an old monitor
  Ghost          race your best time, see-through, in the 3D view
  Music volume, Effects volume, Effects device (Sound Blaster or PC speaker)


Command line
------------
  skyroads.exe --help      all options
  skyroads.exe --version   the version


Licences
--------
SkyRoads is copyright Bluemoon Interactive. LICENSE.txt has the terms of
SkyRoads Definitive: the MIT License for what was written for it, and no
licence on the parts that reproduce the original game.
SkyRoads Definitive uses SDL, ANGLE, Nuked OPL3 and others: see
THIRD_PARTY.md and the licenses folder. nuked-opl3.dll may be replaced with
your own build of Nuked OPL3 (LGPL).
