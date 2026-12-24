# Building and how the port works

## Repository layout

| Folder | What is in it |
|---|---|
| `src/` | the port: the loader for the player's `GW.EXE`, the DOS/DPMI emulation, the hooks, the launcher, widescreen, controls, network, sound glue |
| `engine/` | the Gene Wars engine re-implementation (EngineRewrite by Mefistotelis, GPLv2+): the Bullfrog library on SDL3 and the game functions rewritten in C++ |
| `res/` | the launcher's font and logo, the short changelog it shows, the release README and the licences shipped with the release |
| `tools/` | build scripts: link symbols from the symbol file, shaders, and the converters for the files in `res/` |
| `docs/` | this file and `gw_v11_symbols.md`, the verified addresses of GW.EXE v1.1 (the build generates the link symbols from it) |

`build/`, `build-dist/` and `dist/` are build output and are not committed.

## How it works

`gwport.exe` contains **no original game code or data**. At startup it reads
the player's own `GW.EXE` (v1.1, verified by size and CRC32), maps its code and
data into memory and applies its 25,000 relocations (`src/le.c`). The game code
then runs directly on the CPU.

Everything DOS-specific traps on Windows and is emulated (`src/trap.c`):

| What the game does | Where it's handled |
|---|---|
| `int 21h` file, memory and vector calls (Watcom C runtime) | `dos.c` |
| `int 31h` DPMI calls (DOS/4GW extender) | `dpmi.c` |
| BIOS interrupts and I/O ports | `bios.c` |
| Timer interrupt (IRQ0) from the programmed PIT rate | `irq.c` |
| Loading fake selectors into segment registers | `trap.c` |

Watcom's startup code (`cstrt386`) is replaced by `setup_runtime()` in `main.c`.

Higher-level game and library functions are replaced with C and C++ code
through hooks (`hook.c`, `hookthunk.S`), the same approach KeeperFX and swars
use: screen, palette, input, sound and CD music (the CD becomes a virtual drive
`Q:` mapped to the game folder, the music tracks come from
`GAME\MUSIC\*.mp3`), movies, network play over TCP, and parts of the map
drawing and path finding. The game's own `config.ini` is never read; the port
generates one.

Addresses for GW.EXE v1.1 live in `docs/gw_v11_symbols.md`, `src/gwv11.h` and
next to the hooks that use them.

## Building

MSYS2 with the 32-bit MinGW toolchain (`C:\msys64\mingw32`) and the SDL3
MinGW development package (`SDL3-devel-3.x-mingw` from SDL's releases; the
build uses its `i686-w64-mingw32` folder). Run from PowerShell in the
repository root (the MSYS2 shell's temp directory setup breaks GCC in some
environments), and tell make where you unpacked SDL3 (MSYS2 path style):

```
$env:PATH = "C:\msys64\mingw32\bin;C:\msys64\usr\bin;$env:PATH"
make SDL3=/c/libs/SDL3-3.4.18/i686-w64-mingw32
```

Without `SDL3=` the `Makefile`'s default is used (the maintainer's folder);
`MINGW=` likewise changes the toolchain folder (default `/c/msys64/mingw32`).

Output: `build\gwport.exe` and `build\SDL3.dll`.

Releases are git tags `vM.X.Y` (X: major milestones, Y: releases since the
last one; up to v1.0.7 every commit was tagged). The build takes
`git describe --tags` into `build\gen\version.h` (between releases e.g.
`v1.0.7-3-g9ea1f83`),
shown in the launcher and on the first line of `gwport.log`. `CHANGELOG.md` is
the full list of changes and goes into the release as `CHANGELOG.txt`;
`res/changelog_short.md` is the grouped one built into the launcher's Changes
page (`tools/changelog2h.py` → `build\gen\changelog.h`).

`make dist` makes the build for players: no console window (Windows
subsystem) and no debug info, compiled in `build-dist\`, packaged in
`dist\GWPort\` as `gwport.exe`, `SDL3.dll`, `README.txt` (from
`res/release-readme.txt`), `CHANGELOG.txt` and the licences of the Audiowide
font and GWRecomp. No game files go in; the logs (`gwport.log`, the game's
`GW.ERR`) are still written in the game folder.

The shaders are compiled ahead of time into headers in
`engine/bflibrary/src/x86-win-sdl/shaders/`: `py -3.11 tools/build_shaders.py`
and `py -3.11 tools/build_slang.py` (both need the Windows SDK's `dxc`).

## Running

Run `gwport.exe` (with `SDL3.dll` next to it) without arguments: the launcher
opens. Choose the Gene Wars `GAME` folder (patched to v1.1) with Browse, set the
view, screen, game speed and films, and press START. Every change is saved
in `gwport.ini` next to `gwport.exe`. With "Skip" the next start skips
the launcher; hold Shift while starting, or pass `--launcher`, to see it again.
Copied into the `GAME` folder, `gwport.exe` uses that folder by default.

`--game-dir <path to GAME>` starts the game at once and ignores `gwport.ini`;
the options then come from the `GWPORT_*` variables.

## The game folder

The port needs a Gene Wars v1.1 `GAME` folder. Of the CD's files it uses the
game and its data; it does not need the installer, the patch readmes,
`DOS4GW.EXE` (the runtime loader replaces it), the Miles sound drivers in
`SOUND\` (only `SOUND.DAT`, `MUSIC.DAT` and `BULLFROG.SBK` are read),
`SETSOUND.EXE`, `CONFIG.INI` (generated), the Windows version's DLLs and
`GENEWARS.EXE`, or `MAIN.MAP`. The CD music goes into `GAME\MUSIC\` as MP3
files; the `S\` folder holds the hidden game.
