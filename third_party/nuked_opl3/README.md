# Nuked OPL3 v1.8

This directory vendors the Nuked OPL3 emulator core by Nuke.YKT for the
standalone SkyRoads product audio renderer.

- Upstream: <https://github.com/nukeykt/Nuked-OPL3>
- Version declared by the sources: 1.8
- Copyright: 2013-2020 Nuke.YKT
- License: GNU Lesser General Public License, version 2.1 or (at your option)
  any later version
- Local provenance: copied from
  `port_forge/third_party/nuked_opl3/` on 2026-07-27; the C and header files
  are byte-for-byte identical

`opl3.c` and `opl3.h` retain their complete upstream copyright and license
headers. `COPYING.LESSER` contains the LGPL 2.1 license text.

The standalone product compiles this C implementation as its audible OPL
synthesizer. It is intentionally vendored here so the product's transitive
source and binary closure does not depend on PortForge. The target-proven
SkyRoads register semantics live in the clean-room music sequencer; Nuked OPL3
turns that register stream into deterministic PCM. A physical AdLib card has
analog output and no single uniquely authoritative PCM waveform, so the
resulting PCM hashes establish this licensed emulator implementation's
reproducibility rather than target-hardware waveform identity.
