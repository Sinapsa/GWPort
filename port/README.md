# Gene Wars native port (gwport)

Runs the original DOS game natively on 32-bit/64-bit Windows, without DOSBox.

## How it works

`gwport.exe` contains **no original game code or data**. At startup it reads
the player's own `GW.EXE` (v1.1, verified by size and CRC32), maps its code and
data into memory and applies its 25,000 relocations (`le.c`). The game code then
runs directly on the CPU.

Everything DOS-specific traps on Windows and is emulated (`trap.c`):

| What the game does | Where it's handled |
|---|---|
| `int 21h` file, memory and vector calls (Watcom C runtime) | `dos.c` |
| `int 31h` DPMI calls (DOS/4GW extender) | `dpmi.c` |
| BIOS interrupts and I/O ports | `bios.c` |
| Timer interrupt (IRQ0) from the programmed PIT rate | `irq.c` |
| Loading fake selectors into segment registers | `trap.c` |

Watcom's startup code (`cstrt386`) is replaced by `setup_runtime()` in `main.c`.

Higher-level game and library functions are replaced with C code through
hooks (`hook.c`, `hookthunk.S`), the same approach KeeperFX and swars use. The
first replaced module is CD audio (`cdaudio.c`): the CD becomes a virtual drive
`Q:` mapped to the game folder, and the CD music tracks come from `GAME\MUSIC\*.mp3`.
The game's own `config.ini` is never read; the port generates one.

Addresses for GW.EXE v1.1 live in `gwv11.h` and next to the hooks that use them.
`tools/` has the Python scripts used to analyse GW.EXE (LE parser, MAIN.MAP
parser, symbol transfer).

## Status

Starts, initialises the C runtime, timer, memory manager and CD check, then
stops at video setup (VESA). Next: SDL3 replacements for the Bullfrog screen,
palette, mouse and keyboard functions.

## Building

MSYS2 with the 32-bit MinGW toolchain (`C:\msys64\mingw32`) and the SDL3
MinGW development package. Run from PowerShell (the MSYS2 shell's temp
directory setup breaks GCC in some environments):

```
$env:PATH = "C:\msys64\mingw32\bin;C:\msys64\usr\bin;$env:PATH"
make -C port
```

Output: `build\gwport.exe` and `build\SDL3.dll`.

Versions are git tags `v0.X.Y` (X: major milestones, Y: commits since the
last one); the build takes `git describe --tags` into `build\gen\version.h`,
shown in the launcher and on the first line of `gwport.log`. `CHANGELOG.md`
(written by hand, one section per milestone) is built into the launcher's
Changes page (`res/changelog2h.py` → `build\gen\changelog.h`) and goes into
the release as `CHANGELOG.txt`.

`make -C port dist` makes the build for players: no console window (Windows
subsystem) and no debug info, compiled in `build-dist\`, packaged in
`dist\GWPort\` as `gwport.exe`, `SDL3.dll` and `README.txt` (from
`port\dist-README.txt`). No game files go in; the logs (`gwport.log`, the
game's `GW.ERR`) are still written in the game folder.

`port\run-test.ps1` builds, runs the port against the game folder for a few
seconds and prints the log (`gwport.log` in the game folder). `-Trace` logs
every DOS call.

## Running

Run `gwport.exe` (with `SDL3.dll` next to it) without arguments: the launcher
opens. Choose the Gene Wars `GAME` folder (patched to v1.1) with Browse, set the
view, screen, game speed and films, and press START GAME. Every change is saved
in `gwport.ini` next to `gwport.exe`. With "Start directly" the next start skips
the launcher; hold Shift while starting, or pass `--launcher`, to see it again.
Copied into the `GAME` folder, `gwport.exe` uses that folder by default.

`--game-dir <path to GAME>` starts the game at once and ignores `gwport.ini`;
the options then come from the `GWPORT_*` variables (`play.ps1`, `run-test.ps1`).

## Game folder used for development

`GWPort\` at the repository root (not committed) is a copy of the Gene Wars
v1.1 CD with only the files the port uses; `play.ps1` and `run-test.ps1` run
against `GWPort\GAME` by default (`-GameDir` to change it). The untouched
original CD stays in `references\Gene_Wars_ISO` (not committed either); files
needed later are copied over from there. Left out of the copy:

- the installer (`INSTALL\`, `INSTALL.EXE`, `README.TXT`), the patch readmes
  (`readp1*.txt`) and the pre-patch backup;
- what the port replaces: `DOS4GW.EXE` (the runtime loader), the Miles sound
  drivers in `SOUND\` (`*.DIG`, `*.MDI`, `*.LST`, FM patches; only
  `SOUND.DAT`, `MUSIC.DAT` and `BULLFROG.SBK` stay), `SETSOUND.EXE`,
  `CONFIG.INI` (generated) and the Windows version's DLLs and `GENEWARS.EXE`;
- `MAIN.MAP` (only the `tools\` scripts read it, from the original).

`MUSIC\` (the CD audio tracks as MP3) is inside `GAME\`. The `S\` folder is
kept.
