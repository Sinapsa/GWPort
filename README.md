# GWPort - Gene Wars for modern Windows

GWPort runs Bullfrog's Gene Wars (1996) natively on Windows, without DOSBox:
widescreen and map zoom, modern mouse controls, order queues, network play
over the internet, screen filters, CD music from MP3 files and a launcher for
all settings.

It contains no game files. You need your own copy of Gene Wars, patched to
version 1.1; `gwport.exe` loads its `GW.EXE` at startup.

- Download: the [Releases](../../releases) page (unzip, start `gwport.exe`,
  choose your Gene Wars GAME folder). `README.txt` in the zip explains the rest.
- How the port works and how to build it: [port/README.md](port/README.md).
- Changes: [CHANGELOG.md](CHANGELOG.md).

## Licence

GWPort is free software under the GNU General Public License, version 2 or
(at your option) any later version: see [LICENSE](LICENSE). It builds on the
Gene Wars engine re-implementation by Mefistotelis (`EngineRewrite/`, GPLv2+).
The water and GOOP effects started as a port of GWRecomp's (MIT,
[port/res/LICENSE-GWRecomp.txt](port/res/LICENSE-GWRecomp.txt)); the launcher's
Audiowide font is under the SIL Open Font License
([port/res/OFL-Audiowide.txt](port/res/OFL-Audiowide.txt)); the CRT Guest
shaders keep their own licence (see their sources).

Gene Wars is (c) Bullfrog Productions / Electronic Arts. This project is not
affiliated with them.
