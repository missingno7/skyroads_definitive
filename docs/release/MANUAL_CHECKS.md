# Release checks by hand

What `tools/edition_sweep.sh`, the test suite and `tools/package_release.sh`
cannot check. Do these with the release ZIP (`out/release/`), unpacked
somewhere new, before handing it out.

The packages are made by CI: push a tag `v<version>` and the Release
workflow builds both and opens a draft release with them
(`.github/workflows/release.yml`); run by hand, it keeps them as artifacts of
the run. Publishing the draft is the last step, after these checks.

## Linux

- [ ] A Linux desktop (not WSL): unpack the `tar.gz`, start `./skyroads`. It
      opens, plays a road with sound, and goes fullscreen and back.
- [ ] Both Wayland and X11 sessions, if available.
- [ ] A gamepad, and a file dialog (pack menu: import a picture).
- [ ] `ldd ./skyroads`: SDL and Nuked OPL3 come from the program's folder.

## Install and first start

- [ ] A Windows PC that never had the build tools (no MSYS2, no Visual
      Studio): unpack, start `skyroads.exe`. It opens without a console
      window, shows the icon in the taskbar, and asks for games.
- [ ] Windows 10, if available: the same.
- [ ] Drop a game folder onto the window, then a game ZIP. Both appear.
- [ ] Right-click `skyroads.exe` → Properties → Details: the version of the
      release.
- [ ] SmartScreen: note what it says on the first start (the program is not
      signed).

## Input

- [ ] A gamepad: steer, jump, menus, Start opens the settings.
- [ ] Unplug the gamepad while driving, plug it back in.
- [ ] Mouse: the volume bars drag; settings click and scroll.

## Displays

- [ ] Alt+Enter and F11: fullscreen and back, also while driving.
- [ ] A second monitor: drag the window across, go fullscreen there.
- [ ] Windows display scaling at 150% or more: the launcher and settings
      are sharp and the right size.
- [ ] A high refresh rate display: the frame rate (Settings → Show frame
      rate) follows it in the 3D view.

## Sound

- [ ] Music and effects volume change while you listen.
- [ ] Effects device → PC speaker during a road: the next effect beeps.
- [ ] Unplug headphones (or switch the audio device) while playing: the
      game goes on; note whether the sound follows.

## Records

- [ ] Finish a road: the result card, a new best time, the ghost on the next
      attempt.
- [ ] Watch a replay, seek and step.
- [ ] Quit and start again: records, replays and settings are kept.
- [ ] `%APPDATA%\SkyRoadsDefinitive\SkyRoads\skyroads.log` exists and shows
      the version on its first line.

## Editor

- [ ] Make a pack, edit a map in 2D and 3D, playtest, save, play it from the
      library.
