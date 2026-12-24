# Slang shader sources (RetroArch format)

Copied unchanged from [libretro/slang-shaders](https://github.com/libretro/slang-shaders)
(master, 2026-12-16), keeping their paths under `crt/`:

- `crt/crt-guest-advanced.slangp`, `crt/crt-guest-advanced-ntsc.slangp` and the
  passes they use under `crt/shaders/guest/advanced/` and `crt/shaders/guest/hd/`:
  CRT - Guest - Advanced and its helpers, Copyright (C) 2018-2025 guest(r),
  GNU General Public License version 2 or later (see each file's header).
- `crt/shaders/guest/advanced/ntsc/ntsc-pass1..3.slang`: "NTSC-Adaptive",
  based on Themaister's NTSC shader. These three files carry no licence
  header; they come from the same repository and preset as the GPL files above.
- `crt/shaders/guest/advanced/stock.slang`: a pass-through, no header.

`gw/gw-ntsc.slangp` is the port's own preset: the NTSC passes of
crt-guest-advanced-ntsc alone, for the NTSC option under any filter.

`tools/build_slang.py` turns the presets into `../chain_*.h` (DXIL for SDL's GPU
renderer on Direct3D 12); see its header for how a pass is converted. The LUT
pictures of the presets are not copied: they are only read at non-default
settings (LUT colours off), and the runner binds a black texture for them.
