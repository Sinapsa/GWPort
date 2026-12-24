# engine/ in GWPort: origin and changes

This folder is the Gene Wars engine re-implementation by Mefistotelis
(<https://github.com/mefistotelis/genewars>), GNU General Public License
version 2 or later. GWPort imported it on 2026-12-08 as a copy, without its
git history (GWPort commit "Initial import: EngineRewrite skeleton"), and has
changed it since; the git history of GWPort records each change. It stays
under the GPL, version 2 or later.

GWPort builds only part of it (see the `Makefile` in the repository root): the
Bullfrog library on SDL3 and the game functions rewritten here run inside the
port, linked to the player's own `GW.EXE`. The autotools files below are
upstream's and are not used by GWPort's build.

**Added by GWPort** (2026-12-08 to 2026-12-24):

- `bflibrary/src/x86-win-sdl/`: `sscreen.cpp` (the screen on SDL3: widescreen,
  scaling, filters, in-between pictures), `spalette.cpp`, `swindows.cpp`
  (window and input), `sdl_internal.h`; `shaders/` (CRT Pro, NTSC and the
  CRT Guest chains, compiled to DXIL; `shaders/slang/` holds the unchanged
  libretro sources, see its README);
- `bflibrary/include/bfscreen.h`, `bfwindows.h`, `src/general/poly_setup.c`;
- `bfsoundlib/`: `include/ail_sdl.h`, `src/x86-win-sdl/ail_sdl.c` (an SDL3
  mixer in place of Miles AIL), `cd_mp3.c` (CD music from MP3 files),
  `dr_mp3.h` (dr_mp3 by David Reid, public domain / MIT-0);
- `bio/src/mapdisp.cpp` (MapDisplay functions), `bio/src/pathfind.cpp` (A*
  path finding).

**Changed by GWPort** (structures and signatures matched to Gene Wars v1.1,
the rewritten functions filled in): `bflibrary/include/bfmouse.h`,
`bfpalette.h`, `bftext.h`, `bftypes.h`, `poly.h`,
`bflibrary/src/general/poly.c`, `bfsoundlib/include/listsamp.h`,
`bio/include/map.hpp`, `mapdisp.hpp`, `bio/src/map.cpp`.

**Removed by GWPort**: `bio/res/genewars-64.png`, `genewars-64.ico` and
`genewars-128.png` (the upstream icon, made of the game's creature art), and
the icon line of `bio/res/bio_stdres.rc`.

---

# Genewars engine re-implementation

This is re-implementation of the game binary for Genewars produced by Bullfrog
and released in 1996.

At the moment it is incomplete, and it's hard to tell if it will ever be.
But it's a good start if you want to work on the game, by either continuing
the re-implementation, or understanding how the game mechanics work, or
maybe write tools or patches for the game.

## What it does, if you run it?

Nothing. It's not implemented to the point where it would display anything.

If you're just a player, and not a programmer / researcher, then this is not
a project for you.

## What is there, and what is not?

All the interfaces from the game are defined. But most functions are not
implemented. So this contains little code, mostly interfaces and organization
for the code - classes, structs, enumerations, declarations of functions and
methods.

All the files can be compiled and linked using a modern version of GCC/G++.

## Building.

To generate build scripts, use autotools:

```
autoreconf -ivf
```

Then, to build the 32-bit executable on Linux:


```
mkdir -p release; cd release
CFLAGS="-m32" LDFLAGS="-m32" PKG_CONFIG_PATH="/usr/lib/i386-linux-gnu/pkgconfig" ../configure
make V=1
```

To build 32-bit executable on Windows using MinGW32 from MSYS2:

```
mkdir -p release; cd release
PATH="/mingw32/bin:$PATH" CFLAGS="-m32" LDFLAGS="-m32" ../configure
PATH="/mingw32/bin:$PATH" make V=1
```

EOF
