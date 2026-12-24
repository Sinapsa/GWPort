# GWPort - Gene Wars for modern Windows

GWPort runs Bullfrog's Gene Wars (1996) natively on Windows, without DOSBox:
widescreen and map zoom, modern mouse controls, order queues, network play
over the internet, screen filters, CD music from MP3 files and a launcher for
all settings.

It contains no game files. You need your own copy of Gene Wars at version
1.1; `gwport.exe` loads its `GW.EXE` at startup. A 1.0 copy is patched by the
launcher from the official 1.1 patch, which you supply.

- Download: the [Releases](../../releases) page (unzip, start `gwport.exe`,
  choose your Gene Wars GAME folder). `README.txt` in the zip explains the rest.
- How the port works and how to build it: [docs/BUILDING.md](docs/BUILDING.md).
- Changes: [CHANGELOG.md](CHANGELOG.md).

## Screenshots

**Modern wide, zoomed out.** The map fills the screen and the mouse wheel
zooms from 0.5× to 2×; here the whole island fits, with a specialist's route.

![Modern wide view zoomed out, with a specialist's route across the island](docs/shots/ModernWideWithPaths.png)

**Order queues.** Hold Shift and click to line up orders. Queued buildings wait
as blue blueprints on their sites, and a line shows the way between them.

![An engineer with two queued buildings shown as blue blueprints](docs/shots/BuildingQueue.png)

**Screen filters.** CRT Guest with NTSC colour, drawn on the graphics card
(a crop of a 4K screen at full size). Sharp, CRT Pro and EPX smoothing are
also there.

![The game under the CRT Guest filter with NTSC colour](docs/shots/CRTandNTSCFilter.png)

**Network play.** Host or join over TCP/IP from the game's own Multiplay
screen, on your own network or over the internet.

![The Multiplay screen hosting a game](docs/shots/MultiplayerScreen.png)

**The launcher.** Continue your newest save, start any of the 24 levels, and
set every option before the game starts.

| Play | Options |
|---|---|
| ![The launcher's Play page](docs/shots/LauncherPlay.png) | ![The launcher's Options page](docs/shots/LauncherOptions.png) |

## Licence

GWPort is free software under the GNU General Public License, version 2 or
(at your option) any later version: see [LICENSE](LICENSE). It builds on the
Gene Wars engine re-implementation by Mefistotelis (`engine/`, GPLv2+).
The water and GOOP effects started as a port of GWRecomp's (MIT,
[res/LICENSE-GWRecomp.txt](res/LICENSE-GWRecomp.txt)); the launcher's
Audiowide font is under the SIL Open Font License
([res/OFL-Audiowide.txt](res/OFL-Audiowide.txt)); the CRT Guest
shaders keep their own licence (see their sources).

Gene Wars is (c) Bullfrog Productions / Electronic Arts. This project is not
affiliated with them.
