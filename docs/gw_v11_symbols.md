# GW.EXE v1.1 symbols

Addresses in the Gene Wars v1.1 executable (build "Nov 26 1996", 1251658 bytes,
CRC32 `79539f5f`) that the port relies on or has identified.

All addresses are **object offsets**:
- **code**: object 1. The port refers to it as `CODE(off)` and the hook offsets are in this space.
- **data**: object 3 (DGROUP). The port refers to it as `D8/D16/D32(off)`.

Names in `symbols_v11.csv` (transferred from the older MAIN.MAP) are only hints.
An entry here is marked *verified* only after the code was checked by disassembly.

Status values:
- **guessed**: name from the symbol transfer, not yet checked.
- **verified**: checked by disassembly; the behaviour and signature are understood.
- **hooked**: entry replaced with a jump to port code (`hook_jump`), and the original is no longer run.
- **wrapped**: entry redirected to port code that still calls the original through a trampoline (`hook_wrap`).
- **rewritten**: replaced by an implementation in EngineRewrite (the path is in Notes) and hooked in. The original is no longer run.
- **patched**: data or code bytes are written at load time.

**Linking.** The port links EngineRewrite code straight to the game: `tools/gen_gwlink.py` turns this file into linker symbols.
- Data rows whose Name starts with a C identifier in backticks become `_name = gw_image + 0xF0000 + offset`.
- Code rows that are *verified* and have a `wc`/`cdecl` signature get a cdecl call stub into the original. EngineRewrite can call those functions by their normal names.
- Code rows that are hooked, wrapped or rewritten get no stub.
- Rows marked *guessed* are never linked.

Names here must therefore be the EngineRewrite names, and must not collide with C library names.

Calling conventions:
- **wc**: Watcom register convention. Arguments go in EAX, EDX, EBX, ECX, the result comes back in EAX, and the function preserves all other registers.
- **cdecl**: arguments on the stack, caller pops. These functions also preserve ECX/EDX.

## EngineRewrite structs checked against v1.1

| Struct | Header | Size | Status | Notes |
|---|---|---|---|---|
| `TbDisplayStruct` | bflibrary/include/bfscreen.h | 118 | verified | It had no `#pragma pack(1)` (Palette would have been at 116); fixed. There are static asserts on the size, ScreenMode @100 and Palette @114. |
| `TbScreenModeInfo` | bfscreen.h | 38 | verified | Packed now (Available @6). EngineRewrite's `gscreen.cpp` table puts the VESA mode numbers on the 24-bit rows, but v1.1 has them on the 8-bit rows. The port uses the game's own table. |

Prototypes corrected to the v1.1 signatures: LbScreenSetup (4 args, not 6), LbScreenIsModeAvailable, LbScreenSetGraphicsWindow, LbScreenSetupAnyMode, LbScreenFindVideoModes/Swap/WaitVbi/Reset/Lock/Unlock, LbPaletteGet/Set, LbMousePlace/Remove/Suspend, LbTextSetWindow, LbWindowsControl.

## C runtime / startup

| Offset | Obj | Name | Signature | Status | Notes |
|---|---|---|---|---|---|
| 0x9f96c | code | `_cstart_` | entry | verified | LE entry point. The port skips it and sets up the runtime itself. |
| 0x9fb06 | code | (in `_cstart_`) | | verified | Stores DS into `saved_ds`. |
| 0x9fc38 | code | `__GETDS` | `mov ds, cs:[0x9fc41]` | verified | Called at the start of every interrupt handler. |
| 0x9fc41 | code | `saved_ds` | u16 | patched | Set to the flat DS at load. When it was 0, every interrupt handler ran with DS = null. |
| 0xb871c | code | `__InitRtns` | wc(0xFF) | verified | |
| 0xb86cd | code | `__CMain` | wc() | verified | |
| 0xb75c.. | data | `_dynend`, `_curbrk`, `_LpCmdLine`, `_LpPgmName`, `_psp`, `_STACKLOW`, `_STACKTOP` | | verified | See `port/src/gwv11.h`. |
| 0xb78c / 0xb78e / 0xb78f | data | `__no87`, `__Extender`, `__ExtenderSubtype` | u8 | patched | |
| 0x14ca8 | data | `*SCRATCH` pointer | ptr | patched | Gets an early 8 KB buffer. The original wrote to DOS address 0. |
| 0x9def6 | code | `int386(int, in, out)` | wc | verified | Watcom. Goes through 0xabb43 `int386x` → the `int N; ret` table at 0xc2392. |
| 0xb84de / 0xb8510 | code | `_dos_getvect` / `_dos_setvect` | wc | verified | |
| 0x86c10 | code | `gw_memset(p, v, n)` | wc | verified (by use) | Watcom `memset`. |

## Memory manager

| Offset | Obj | Name | Signature | Status | Notes |
|---|---|---|---|---|---|
| 0x821f0 | code | `setup_memory_pools` | wc() → 1 | wrapped | Runs once. Collects DOS blocks (DPMI 0100: a 64 KB reserve, then the largest blocks in 1 KB steps, segment<<4 = address) and extended blocks (malloc, 16 MB downwards) into the pool table, then builds the free list. Wrapped in `mem.c` to relocate the port's fake DOS addresses. |
| 0x82680 / 0x826d0 | code | `dos_alloc(size)` / `dos_free(sel)` | wc | verified | dos_alloc returns `sel<<16 \| seg`. |
| 0x81e00 | code | `mem_alloc(size)` | wc | verified | Allocator for normal memory. Uses free-list nodes whose pool entry has selector 0; falls back to DOS memory. |
| 0x81e90 | code | `mem_alloc_dos(size)` | wc | verified | Allocator for DOS memory. Uses nodes whose pool entry selector is ≠ 0. |
| 0x889ec | code | `mem_setup_entry(entry)` | wc → 1 / -100 / -101 | verified | Uses flag bit 1 of the memory-table entry to choose `mem_alloc_dos`. |
| 0x88ac0 | code | `mem_setup_table(table)` | wc | verified | |
| 0x86c40 | data | pool table | 256 × {u32 linear, u32 selector, u32 size} | verified | selector ≠ 0 means DOS memory. |
| 0x87840 | data | free list | 256 × 18-byte node {u32 linear, u32 size, next, prev, …, u8 used @+0x10, u8 pool index @+0x11} | verified | |
| 0x4080 | data | memory table entry `*VESA` | 44-byte entry {char name[28], ptr\* @+0x1c, end\* @+0x20, u32 size @+0x24, u32 flags @+0x28} | verified | Flag 1 = DOS memory. |

## Screen (Bullfrog library, gscreen/sscreen)

| Offset | Obj | Name | Signature | Status | Notes |
|---|---|---|---|---|---|
| 0x862f0 | code | `LbScreenSetup(mode, w, h, pal)` | wc → calls AnyMode | verified | |
| 0x86300 | code | `LbScreenIsModeAvailable(mode)` | wc | verified | Scans the modes on first use (`lbScreenModesScanned`). |
| 0x9ca54 | data | `lbScreenModesScanned` | int | verified | Set once LbScreenFindVideoModes has run. |
| 0x86338 | code | `LbScreenSetGraphicsWindow(x, y, w, h)` | wc | verified | |
| 0x8fd40 | code | `LbScreenSetupAnyMode(mode, w, h, pal)` | cdecl | rewritten | ER `bflibrary/src/x86-win-sdl/sscreen.cpp`: opens or resizes the SDL window; PhysicalScreen becomes an SDL-presented buffer. |
| 0x8ff14 | code | `LbScreenReset()` | wc | verified | int 10h back to the old mode. Harmless, left as is. |
| 0x8ff60 | code | `LbScreenLock/Unlock` | wc → 1 | verified | |
| 0x8ff90 | code | `LbScreenFindVideoModes()` | wc | rewritten | ER `x86-win-sdl/sscreen.cpp`: marks the 8-bit modes as available. |
| 0x8ffe0 | code | `LbScreenSwap()` | wc | rewritten | ER `x86-win-sdl/sscreen.cpp`: MousePlace → copy WScreen → MouseRemove → LbScreenLimitFrameRate → LbScreenPresent → LbWindowsControl. LbScreenPresent (port side) converts the picture to 32-bit and doubles it with EPX on all cores through `lbParallelFor` (set by port `pool.c`). |
| 0x907f8 | code | `LbScreenWaitVbi()` | wc | rewritten | ER `x86-win-sdl/sscreen.cpp`: presents if the palette changed (with vsync only while no frames come: `lbScreenPaletteNeedsPresent`), pumps input, paces to 70 Hz. |
| — | port | `lbScreenVSync` / `lbScreenSwapping` / `lbScreenPaletteNeedsPresent()` / `lbScreenPresentDone` / `lbScreenRefreshNs()` | | new (ER) | ER `sscreen.cpp`, no v1.1 counterpart. `lbScreenVSync` (default 1, `GWPORT_VSYNC=0`): `SDL_SetRenderVSync` when the window is made, and in-between pictures paced by the presents. `lbScreenSwapping`: 1 while LbScreenSwap calls `lbScreenBeforePresent` (the physical screen still holds the last frame). `lbScreenPaletteNeedsPresent()`: 0 while vsync is on and a frame was paced in the last 50 ms. `lbScreenPresentDone`: when the last SDL_RenderPresent returned; `lbScreenRefreshNs()`: the display's refresh period (zoom.c times glide pictures to the refresh they are seen at). |
| — | port | `lbScreenAreaH` / TbScreenView `view_w`, `view_h` | | new (ER) | ER `sscreen.cpp`, no v1.1 counterpart. `view_w/h` > 0: the shape the presenter fits to the output instead of the screen's (the Modern wide canvas has a margin round the view, zoom.c). `lbScreenAreaH`: the height in output pixels of the last area (the cap texture's when capped), for zoom.c to round the crop offset to whole output pixels. |
| — | port | `LbScreenLimitFrameRate()` / `lbFrameRateLimit` / `lbFrameCount` | cdecl | new (ER) | ER `sscreen.cpp`, no v1.1 counterpart. Ends a game frame: waits to keep frames ≤ `lbFrameRateLimit` (default 60, which is also the game speed: one turn per frame; late frames are caught up unless more than 100 ms behind; env `GWPORT_FPS_LIMIT`, 0 = off). Called from LbScreenSwap and the vga.c blitter wrappers. The DOS game was paced only by the hardware, so without it per-frame edge scrolling and menu animations ran ~10x too fast (280 fps). |
| — | port | `LbMouseSetGrab(TbBool)` / `lbMouseGrab` | cdecl | new (ER) | ER `swindows.cpp`, no v1.1 counterpart. Confines the mouse to the window (SDL mouse grab, which is released while unfocused). On by default; Scroll Lock toggles it (the key is not passed to the game); env `GWPORT_NOGRAB` turns it off. Applied when the window opens. |
| 0x90090 / 0x90248 / 0x90348 | code | `LbScreenSwapBoxClear` / `SwapClear` / `SwapBox` | | guessed | Not hooked yet. They write to PhysicalScreen (our buffer) but do not present. |
| 0x93a00 / 0x93ad0 / 0x93ba4 | code | VESA set mode / get info / mode available | | verified (by call site) | No longer reached. |
| 0x93a5c | code | `LbVesaSetPage(page)` | wc → 1 | hooked | Page in 64 KB units; the current page is at data 0x9f488 (u16) and the granularity at 0x9f48a. The port swaps the emulated VGA window to that bank. |
| 0x9f488 | data | current VESA page / granularity | u16 + u16 | verified | |
| 0xaaf10 | code | `LbTextSetWindow(x, y, w, h)` | wc | verified | Called by SetupAnyMode. Name from the symbol transfer (gtext.cpp, high confidence); it sets the text window at 0xa1438. |
| 0x9ca58 | data | `lbDisplay` (TbDisplayStruct, 118 bytes) | struct | verified | Layout as in EngineRewrite `bfscreen.h`. |
| 0x9ca58 | data | `.PhysicalScreen` | u8\* | patched at setup | |
| 0x9ca5c | data | `.WScreen` | u8\* | verified | |
| 0x9ca70 / 0x9ca74 | data | `.PhysicalScreenWidth/Height` | u32 | verified | |
| 0x9ca78 / 0x9ca7c | data | `.GraphicsScreenWidth/Height` | u32 | verified | |
| 0x9ca90..0x9ca9c | data | `.MouseWindowX/Y/Width/Height` | u32 | verified | |
| 0x9caa0 / 0x9caa4 | data | `.MouseX/Y` | i32 | verified | |
| 0x9caa8 / 0x9caac | data | `.MMouseX/Y` | i32 | verified | |
| 0x9cab0 / 0x9cab4 | data | `.RMouseX/Y` | i32 | verified | |
| 0x9cab8 | data | `.DrawFlags` | u16 | verified | |
| 0x9caba | data | `.OldVideoMode` | u16 | verified | |
| 0x9cabc | data | `.ScreenMode` | u16 | verified | |
| 0x9cabe | data | `.VesaIsSetUp` | u8 | verified | 0 = linear copy in Swap. |
| 0x9cabf..0x9cac7 | data | mouse button state bytes | u8 | verified | |
| 0x9cac9 | data | `.DrawColour` | u8 | verified | |
| 0x9cd30 | data | `lbScreenInitialised` | int | verified | Set by SetupAnyMode, cleared by Reset. |
| 0x9cd2c | data | `lbScreenDirectAccessActive` | u32 | verified (by use) | |
| 0x7bac | data | `lbScreenModeInfo[28]` | 38-byte entry {u16 w, u16 h, u16 bpp, i32 available @6, u32 vga mode @10, char desc[24] @14} | verified | 8-bit modes: 1 = 320x200, 10 = 640x400, 13 = 640x480, 16 = 800x600, 19 = 1024x768, 22 = 1280x1024 (listed as 1200x1024). |

## VGA window users (constants patched to the port's window buffer)

Unrelocated 32-bit operands holding 0xA0000 (or 0xA0280) at these code offsets.
They are patched at load to `vga_window` (see `video.c`, `window_refs[]`).
0x822a4/0x822af/0x82689 also hold 0xA0000 but mean "640 KB DOS limit", so they are **not** window references.

| Operand offsets | Function | Status |
|---|---|---|
| 0xc4b8 0xc4df 0xc501 0xc523 0xc545 | 0xc4a0 `game_copy_wscreen_640x480` (banked, 5 pages) | patched + wrapped (frame limit, then present) |
| 0xc57e 0xc599 0xc5b4 0xc5cf 0xc5ea | 0xc560 `game_clear_screen_640x480` | patched + wrapped |
| 0xd042 0xd04f 0xd12e 0xd1c5 0xd1fb | 0xcfa0 `game_copy_dirty_blocks` (32-pixel blocks, uses the table at 0x9cbf8) | patched + wrapped |
| — | 0xd290 `game_draw_cursor_overlay`: locks the screen (0x8ff60), draws the cursor (0x93c00) at MMouse − 0x15804/08, shows the 64x64 area around it. The menu loop at 0x739ce calls it right after 0xc4a0. | wrapped (presents, no frame limit) |
| 0xd3e5 | 0xd3e0 `game_copy_320x200` (copies every 2nd pixel) | patched + wrapped |
| 0x901a3 0x901fa 0x9042e 0x9046e | library SwapBox/SwapClear/DrawHVLineDirect | patched |
| 0x9e394 0x9e691 0x9e8fa | Smacker playback (screen address argument) | patched |
| 0xb5384 0xb55c6 0xb565e 0xb5747 | Smacker blitters | patched |

## Polygon renderer (poly.asm)

| Offset | Obj | Name | Signature | Status | Notes |
|---|---|---|---|---|---|
| 0xd8963 | code | `setup_vecs(screen, map, screen_width, window_width, window_height)` | wc + 1 stack arg, ret 4 | rewritten | ER `general/poly_setup.c`. Zero arguments leave the setting unchanged. Called from 32 places, mostly with 640/640/480. The in-game map calls it from 0x6c2cc/0x6c38d/0x6c43c (screen = a background-buffer tile, width 0 = keep) and 0x6c6ae. `vid_setup_vecs` (vga.c) only logs (GWPORT_LOGVECS). |
| 0xd19c0 | code | `trig` | | guessed | Triangle drawer; jumps through `render_table` (0xd35d3) to the scanline routines. |
| 0xd4150 | code | `gt_jt` | | verified | Gouraud-textured scanlines; writes the terrain pixels (found with GWPORT_WATCH). |
| 0x100 | data | `poly_screen` | int | verified | vec_screen − vec_screen_width |
| 0x104 | data | `vec_screen` | int (u8*) | verified | |
| 0x108 | data | `vec_map` | int (u8*) | verified | |
| 0x110 | data | `vec_screen_width` | int | verified | Row pitch. |
| 0x114 | data | `vec_window_width` | int | verified | |
| 0x118 | data | `vec_window_height` | int | verified | |
| 0x11c | data | `dither_map` | int | verified | = map |
| 0x120 | data | `dither_end` | int | verified | = map + 16 |

## Palette

| Offset | Obj | Name | Signature | Status | Notes |
|---|---|---|---|---|---|
| 0x9deac | code | `LbPaletteSet(pal)` | cdecl → 1 | rewritten | ER `x86-win-sdl/spalette.cpp`. 768 bytes, 6-bit components. Presents at once unless `lbScreenPaletteNeedsPresent()` says frames are coming (vsync). Other DAC access goes through the emulated ports 0x3C7–0x3C9 (port), which call LbPaletteSetEntry. |
| 0x926f0 | code | `LbPaletteFade` | | guessed | |

## Mouse (smouse)

| Offset | Obj | Name | Signature | Status | Notes |
|---|---|---|---|---|---|
| 0x916f0 | code | `LbMousePlace()` | wc | verified | Draws the cursor into WScreen (the swap code, before a frame is copied out) and locks the pointer (0x9ee5c = 1) until LbMouseRemove. Hooked (status stays verified for its link stub, which ER LbScreenSwap calls): in modern mode, in a level, port `zoom.c` zoom_mouse_place only locks. |
| 0x91824 | code | `LbMouseRemove()` | wc | verified | |
| 0x91908 | code | `LbMouseChangeSprite(spr)` | wc | verified (by call site) | |
| 0x91a68 | code | `LbMouseChangeMoveRatio(x, y)` | wc | verified (by call site) | |
| 0x91ab4 | code | `LbMouseSetup(spr, ratio_x, ratio_y)` | wc | verified | int 33h reset, then function 0Ch with handler 0x91e74 and mask 0x7f. |
| 0x91c74 | code | `LbMouseReset()` | wc | verified | |
| 0x91cf8 | code | `LbMouseSuspend()` | wc | verified | |
| 0x91d5c | code | `LbMouseSetWindow(x, y, w, h)` | wc | verified (by call site) | |
| 0x91da8 | code | `LbMouseSetPosition(x, y)` | wc | verified | |
| 0x91e34 | code | `LbMouseUpdatePosition()` | wc | verified | Applies pending deltas. |
| 0x91e74 | code | mouse event handler | int 33h callback, ends in IRETD | verified | AX = event mask, BX = buttons, SI/DI = mickeys (delta against 0x9ee64/66). Motion: pending = (delta + remainder 0x9ce20/24) / ratio. It **replaces** pending (no accumulation). If 0x9ee5c == 0 and lbScreenDirectAccessActive == 0, it applies the motion at once (MMouse += pending, clip 0x921d4, redraw cursor 0x9258c/0x92340, LbVesaSetPage back), otherwise it leaves it pending. |
| 0x921d4 | code | clip to mouse window | wc | verified | |
| 0x9ce28 | data | `lbMouseInstalled` | u32 | verified | |
| 0x92340 | code | mouse cursor draw into the physical screen | wc | patched | Saves the background at screen offset 0x9ce38 (computed with PhysicalScreenWidth) into 0x9ce3c, sets 0x9ce2c = 1, draws the bitmap 0x9de5c (0xfe transparent). Called by the mouse handler on every move. Modern mode, in a level: port `zoom.c` zoom_cursor_draw skips it (the presenter draws the cursor as a layer). |
| 0x9258c | code | mouse cursor remove from the physical screen | wc | verified | Puts the 0x9ce3c background back at 0x9ce38 when 0x9ce2c is set. |
| 0x9222c | code | mouse cursor clip / size | wc | verified | Width/height from the sprite (+4/+5) into 0x9ce30/0x9ce34; returns 0 when off screen. |
| 0x91824 | code | mouse cursor restore in WScreen + pending motion apply | wc | verified | Copies 0x9ce3c to WScreen + 0x9ce38 when 0x9ce2c is set, then applies 0x9ee68/0x9ee6c. Called by the swap functions. |
| 0x9ca6c | data | mouse cursor sprite | TbSprite \* | verified | +4 width, +5 height. |
| 0x9de5c | data | mouse cursor bitmap | u8[w×h] | verified | Unpacked cursor, 0xfe = transparent. |
| 0x9de54 / 0x9de58 | data | mouse cursor offset X / Y | i32 | verified | Added to the pointer to place the bitmap (minus the hotspot). |
| 0x9ce2c | data | mouse cursor background saved | u32 | verified | 1 while 0x9ce3c holds the background under the cursor. |
| 0x9de4c / 0x9de50 | data | mickey ratio X/Y | i32 | verified | |
| 0x9ee5c | data | mouse suspended / cursor locked | u32 | verified | While set, motion stays pending (see 0x91e74). |
| 0x9ee60 | data | int 33h handler installed | u32 | verified | |
| 0x9ee64 / 0x9ee66 | data | previous mickey SI/DI | i16 | verified | The port zeroes these before each event. |
| 0x9ee68 / 0x9ee6c / 0x9ee70 | data | pending dx / dy / flag | i32 | verified | Applied by 0x91887 (in LbMouseRemove-like code) and 0x91e34. Each event overwrites it, so the port measures deltas from MMouse only. |

## Keyboard

| Offset | Obj | Name | Signature | Status | Notes |
|---|---|---|---|---|---|
| 0x9f6c4 | code | `LbKeyboardOpen()` | wc | verified | Clears lbKeyOn and installs int 9 = 0x9f794. |
| 0x9f708 | code | `LbKeyboardClose()` | wc | verified | |
| 0x9f72c | code | BIOS keyboard poll (int 16h 12h/11h/10h) | wc | verified | int 16h is emulated with a key buffer fed by SDL. |
| 0x9f794 | code | int 9 handler | ISR | verified | Reads port 0x60 and handles E0 prefixes; port 0x61 ack. The port feeds it with SDL key events. |
| 0x9caec | data | `lbExtendedKeyPress` | u8 | verified | |
| 0x9caf0 | data | `lbKeyOn[256]` | u8 | verified | Extended keys at 0x80 + scancode: the scroller reads 0xC8/0xD0/0xCB/0xCD. Port `hotkeys.c` sets them for WASD (after GWRecomp). |
| 0x9cbf0 | data | `lbInkey` | u8 | verified | |
| 0x9cbf1 | data | `lbInkeyFlags` | u8 | verified | |
| 0x9cbf2 / 0x9cbf3 | data | `lbIInkey` / `lbIInkeyFlags` | u8 | verified | |
| 0xa0a64 | data | last scancode (E0 tracking) | u8 | verified | |

## CD audio (cd_ctrl): rewritten in `cdaudio.c` + ER `bfsoundlib/src/x86-win-sdl/cd_mp3.c`

| Offset | Obj | Name | Status |
|---|---|---|---|
| 0xa9520 | code | `cd_init` | hooked |
| 0xa92b0 | code | `cd_play(drive, start, len)` | hooked |
| 0xa93a0 | code | `cd_stop` | hooked |
| 0xa9460 | code | `cd_resume` | hooked |
| 0xa9a40 / 0xa9b90 | code | `cd_set_volume` / `cd_get_volume` | hooked | (set takes 0..254, the game's 0..127 doubled by 0x87c00; get must return 0..127: the game reads it as a signed char, -1 = no volume control) |
| 0xa9090 | code | `mscdex_version` | hooked |
| 0xa0f08 / 0xa1094 / 0xa1220 | data | track start / length / audio flag tables | verified |
| 0xa1283 / 0xa1284 / 0xa1292 / 0xa12a6 | data | first track / last track / drive / count | verified |
| 0x87810 | code | CD countdown timer callback | verified | AIL timer, 5 s period; subtracts 5 from 0x9cad8 (seconds left, set from the track length by 0x878d0); at 0 clears the playing track 0x9cad0 and releases the timer. |
| 0x878d0 | code | play CD track (eax = track) | verified | Gated by 0xa7fd (CD usable). Caller 0x252b0 (sets this+0x11afd = track), from the level start 0x10d2d: when 0x17464 bit 0x10 (music on) it plays track (level % 3) + 2, or resumes (0x87ad0) when 0x7fa49 > 0. |
| 0x87a90 / 0x87ad0 / 0x87b10 | code | pause / resume / stop CD | verified | cd_stop/cd_resume plus stop/start of the countdown timer. |

## Sound (Miles AIL 3.03): replaced by ER `bfsoundlib/src/x86-win-sdl/ail_sdl.c`

The game's linked Miles AIL is replaced at its API: every entry below is hooked (`port/src/sound.c`, cdecl thunks) to `AILSDL_*`, which mixes into one SDL3 float stream (44.1 kHz stereo, linear interpolation). There is no MIDI driver (install_MDI_INI returns "no INI"), and the sequence calls are no-ops. AIL callbacks (EOS, timers) are game cdecl functions; a service thread runs them with the game thread stopped in game code (`irq_call_in_game`, irq.c), as the timer interrupt did on DOS. All AIL entries are cdecl and 16-byte aligned; the debug-trace strings at data 0xefd0–0xfebc name them.

| Offset | Obj | Name | Status |
|---|---|---|---|
| 0xa0110 / 0xa02b0 / 0xa0350 / 0xa0930 | code | AIL_startup / shutdown / set_preference / read_INI | hooked |
| 0xa0d00 / 0xa0e10 / 0xa0f30 / 0xa0fc0 / 0xa1050 / 0xa10e0 | code | AIL_register_timer / set_timer_user / _period / _frequency / _divisor / interrupt_divisor | hooked |
| 0xa11f0 / 0xa1270 / 0xa12e0 / 0xa1360 / 0xa13d0 / 0xa1450 | code | AIL_start_timer / start_all / stop_timer / stop_all / release_timer_handle / release_all | hooked |
| 0xa1770 / 0xa1880 / 0xa19a0 | code | AIL_install_DIG_INI / install_DIG_driver_file / uninstall_DIG_driver | hooked |
| 0xa1a20 / 0xa1c50 / 0xa1cd0 | code | AIL_allocate_sample_handle / release_sample_handle / init_sample | hooked |
| 0xa1d50 / 0xa1e70 / 0xa1f10 | code | AIL_set_sample_file (RIFF WAV PCM) / set_sample_address / set_sample_type | hooked |
| 0xa1fb0 / 0xa2030 / 0xa20b0 / 0xa2130 | code | AIL_start / stop / resume / end_sample (end calls the EOS callback at once) | hooked |
| 0xa21b0 / 0xa2240 / 0xa22d0 / 0xa2360 | code | AIL_set_sample_playback_rate / volume / pan / loop_count | hooked |
| 0xa23f0 / 0xa2500 / 0xa2610 / 0xa2720 / 0xa2830 | code | AIL_sample_status / playback_rate / volume / pan / loop_count | hooked |
| 0xa2940 / 0xa29d0 | code | AIL_set_digital_master_volume / digital_master_volume | hooked |
| 0xa2c00 / 0xa2d20 / 0xa2e30 / 0xa2ed0 / 0xa2f60 | code | AIL_minimum_sample_buffer_size / sample_buffer_ready / load_sample_buffer / set_sample_position / sample_position | hooked |
| 0xa3070 / 0xa3190 / 0xa32b0 / 0xa33d0 | code | AIL_register_SOB / EOB / EOS / EOF_callback (only EOS is used by the game) | hooked |
| 0xa34f0 / 0xa3590 / 0xa36b0 | code | AIL_set_sample_user_data / sample_user_data / active_sample_count | hooked |
| 0xa37c0 / 0xa38d0 / 0xa39f0 | code | AIL_install_MDI_INI / install_MDI_driver_file / uninstall_MDI_driver | hooked |
| 0xa3a70 / 0xa3b80 / 0xa3c00 / 0xa3d20 / 0xa3da0 / 0xa3e20 / 0xa3ea0 | code | AIL_allocate / release / init / start / stop / resume / end_sequence | hooked |
| 0xa3f20 / 0xa3fc0 / 0xa4060 / 0xa40f0 | code | AIL_set_sequence_tempo / volume / loop_count, sequence_status | hooked |
| 0x26980 / 0x26c80 | code | speech request (creature) / narration request | verified | Queue a `speech\<x><bank><nnn>.wav` name (type 0x63 entries in the SoundManager at 0x6df4c). 0x26980 needs the speaker's owner = current player (0x17431) and 0x17464 bit 0x04. |
| 0x25300 | code | speech loader (SoundManager) | verified | Maps the name to a bank (table of `speech\*.spe` names at data 0x5b34; handles at this+0x11afe, 18 × 8 bytes, -1 = closed, closed again by 0x25610), opens it through 0x51d0 → LbFileOpen 0x88c70 (which checks that the file exists first), reads the entry into this+0xfe and plays it with 0x9a1b0. |
| 0x9a1b0 | code | play sample from memory | verified | Same gates as PlaySample; picks a SampleInfo handle by mode (1 any free, 2 same source or free, 3 same source); init, set_sample_file, volume, pan, loops, start. |
| 0xb4270 | code | Smacker MSS sound clock (ms) | hooked | Called through pointer 0xc82c. Counted AIL timer ticks (0xb974, callback 0xb42e0 at ≥ 200 Hz) and refined them with a PIT read (port 0x40, AIL_interrupt_divisor). Under emulation it drifted, and Smacker resynced every few seconds (sound drop-outs, video stutter). Now `AILSDL_ms_clock` (monotonic). |
| 0x83bb0 | code | sound library debug print (eax = text; empty in release) | hooked | logged as `snd: …` |
| 0x9e990 | code | InitAudio | verified | Reads DIG.INI via AIL_read_INI(0xa06f4, 0xa080c); AIL_INI at 0xa06f4 (driver name at 0xa0774); installs via AIL_install_DIG_INI(&0xa06dc); allocates the sample handles of the SampleInfo table 0xa03a4 (25-byte entries, end 0xa06c4); 0xa06c8 = initialised. |
| 0xa03a4 | data | SampleInfo[32] (25 bytes: +0 HSAMPLE, +4 volume, +8 pitch, +10 pan, +14 SourceID, +18 SampleNumber, ...) | table | verified | GWRecomp 0x37A3A4 (its data = mine + 0x2DA000). SampleNumber 99 = speech (SPEECH banks, no name). Port `sound.c` pitch variation reads it to tell sound effects from speech. |
| 0xa06cc | data | sample name table pointer (32-byte entries by SampleNumber, e.g. "STUNNED.WAV") | ptr | verified | GWRecomp 0x37A6CC. Ids 1..98 are sounds (1 WAVES, 2 LUSH, 3 DESERT, 4 BARREN2: the landscape loops; many NULL.WAV); past 98 other data. |
| 0x25a60 | code | SoundManager ComputeVolume (eax = this, edx = XY, bl = volume) | wc | patched | Distance 0x4ed60 from *this (the view centre): full volume to 0xc00, linear to 0 at 0x1a00; 0 when the byte at data 0x6df47 is clear. Port: the curve at 0x25a7f calls `snd_vol` (sound.c). |
| 0x262d8 / 0x2635c | code | ProcessSounds: volume update of a playing thing request (esi = request, ebp = manager) / stop when the volume is ≤ 10 | inline | patched | The same rule as ComputeVolume, then 0x9a480 (set volume by source and id). Port: 0x262ed calls `snd_vol_update` (volume and low-pass); the 10 at 0x2635e is 0. |
| 0x26513 / 0x26089 | code | ProcessSounds: start a request (thing / no thing) with its own volume (+0x11) and pan (+0x14) | inline | patched | Calls 0x90fe0; the result (SampleInfo entry) goes to request+0. Port: both calls go to `wct_snd_start`. |
| 0x26780 | code | Sound(Thing*): submit a request (esi = manager, edi = thing) | wc | patched | Skips it when the distance volume is 0. Request: +4 thing, +8 source, +0x10 sample id, +0x11 volume, +0x14 pan. Port: the curve at 0x26816 calls `snd_vol`. |
| 0x4ed60 | code | distance between two XY (eax = XY*, edx = XY) | wc | verified | Euclidean over 15-bit wrapped differences, square root by 0x86260. |
| 0x90fe0 | code | play sample (eax = source, edx = id, ebx = volume, ecx = pan, 3 stack arguments) | wc | verified | Pops its stack arguments (ret 0xc); returns the SampleInfo entry or 0. |
| 0x9a410 / 0x9a480 / 0x9a510 | code | stop / set volume / set pan of the sample playing for (eax = source, edx = id) | wc | verified | Look up SampleInfo by +14 source and +18 id. |
| 0x6df47 | data | distance volumes in use (SoundManager) | u8 | verified | When clear, ComputeVolume gives 0. |
| 0x9a3db | code | play code stores SampleNumber into the SampleInfo entry, just after AIL_start_sample (0x9a3d0) | inline | verified | So the number is not there yet when start_sample runs; the port asks at the first mix. |
| 0x90fe0 | code | PlaySample | verified | Gated by 0xa06c8, SoundAble 0xb4e8 and 0xb4ea (sounds on). |
| 0x4a90 / 0x4b50 / 0x4b00 | code | read / apply / write SOUND.INI | verified | 11 bytes: [0] sound volume, [4] CD volume (0..127), [8] sounds on, [9] music on (→ 0x17464 bit 0x10), [10] 0x28. Defaults when the file is missing: 127, 50, 1, 1. |

## Movie player

| Offset | Obj | Name | Signature | Status | Notes |
|---|---|---|---|---|---|
| 0x829d0 | code | play a movie with screen-mode switching | wc (eax = name, dl, bl, cl) | verified | dl ≠ 0: play in 320x200 (mode 1), and afterwards set 640x480 (mode 13) again when bit 6 of 0x17661 is set. bl = 0: calls 0x82030(b_screen) first. Returns at once when bit 3 of byte 0x17660 is set (no mode switching either). Formats the path into 0x17551 ("%s%s", CD prefix + name), calls the Smacker player at 0x82add. Called by the intro sequence (0x82983 logo, 0x82996 biointro, 0x829a9 gw.smk with cl = 1) and from 0x57ae, 0x62304, 0x625f2. |
| 0x82add | code | the only call of the Smacker player | call rel32 | patched | GWPORT_NOINTRO=1 redirects it to `movie_play` (port movie.c), which skips paths containing `intro\`. |
| 0x9e2d0 | code | `play_smacker_file(path, edx, flags, ecx)` | wc | verified | Plays a Smacker file; eax = path, bl/bh = flags (bh bit 0 cleared unless 0x9cabc = 1), returns 1. Clears the left-button flag 0x9cac2 first. Calls 0x9e4d8 (DOS memory path when 0xa029c ≠ 0 or flags & 0x84) or 0x9e308. |
| 0x9e49f / 0x9e5fa | code | skip check in the movie loops | inline | verified | Skips on lbKeyOn[Esc] (0x9caf1), [Enter] (0x9cb0c), [Space] (0x9cb29) or the left button (0x9cac2), sampled between frames. A key must stay down across a frame. |
| 0xb47f0 | code | SmackWait | | guessed | |
| 0xe372 / 0xe381 / 0xe394 | data | intro movie names | char[] | verified | `intro\logo.smk`, `intro\biointro.smk`, `intro\gw.smk`. 0xe65f is `intro\biointro.smk` again (single-player intro). |

## Smacker / timers

| Offset | Obj | Name | Status | Notes |
|---|---|---|---|---|
| 0xc71e0 | code | RAD timer init | verified | Reads the BIOS tick count at 0x46C directly. The port emulates BIOS data area reads in the exception handler. |

## Game state

| Offset | Obj | Name | Notes |
|---|---|---|---|
| 0x17660 | data | `runFlags` (RunTimeGameFlags, 2 bytes) | GWRecomp `control.hpp`. Byte 1 bit 0x10 (0x17661) is set by the SALMONAXE typed-code check (0x54cb0) and enables the level select (S / Shift+S) and the in-mission cheat keys; GWRecomp names this bit GameScreenOpen, which does not fit. Port `--debug` (hotkeys.c) keeps it set; the debug overlay shows while it is set. |
| 0x54cb0 | code | typed-code check (SALMONAXE) | wc (eax = the last-keys buffer) | verified | GWRecomp 0x64CB0, called by game() every frame. Returns at once while 0x17661 bit 0x10 is set; else pushes lbInkey (0x9cbf0, as ASCII through 0x10aa28) into the buffer, compares it with the string at 0xdeb6, and on a match sets the bit and plays a sound (0x36c80). |
| 0x96e7 / 0x9725 | code | `=` / `-` keys of a 3D view (object field +0x97d) | inline in the function at 0x94b0 | verified | lbKeyOn[0x0d] / [0x0c]: +1 / −1, with Shift × a constant; Backspace (lbKeyOn[0x0e]) clears +0x3e8..+0x3f4. Probably the mission screen globe. The port takes + / − only in a level (scroll speed). |
| 0x6185b | code | F2 key (lbInkey == 0x3c) | inline | verified | Another F-key use; the cheat F-keys are in the level's key handler (0x117c2). The port's own keys are on the numpad since v0.8.62. |
| 0x117c2 | code | level key handler: switch on lbInkey | inline | verified | F1–F4 (0x3b–0x3e, runFlags 0x17660 bit 1): per player. With the cheat bit (0x17661 & 0x10): F5 (0x127ff) and F6 (0x12bee) put a cheat order in this turn's record (*0x157f4: +0xa action 0x0f, +0 kind 1 / 4, +2 the map point under the pointer, MapDisplay +0xc); F7 (0x12902) needs a selection (0x17434): Effect::Create (0x73bf0) EF_SPIT (0x34) at the pointer aimed at it, with the selection as the spitter (Create's last argument; EF_SPIT case 0x74280 stores it in the effect's thing +0x47 without a null test): the shots never hit the selection and belong to its owner. Left as Bullfrog wrote it (user, 2026-12-17); F8 0x129a1, F9 0x129f1 (calls the Ethereals: two saucers in a test); F10 (0x1283a) kind 0 (+100 GOOP), Ctrl+F10 0x65c70, Alt+F10 0x65d10. Tested 2026-12-17: all work; F7 shows best pressed repeatedly (blue spit shots from the pointer to the selection). |
| 0x66c03 | code | Player::pPA_CHEAT (cheat order) | wc (eax = Player, edx = the order) | verified | Kinds 0..10 (table 0x66bcc). 0: +100 to Player +0x4a7 and +0x4a3 (0x66c68). 1: Plant::Create (0x46b60) species 0 (Terrinium Bulb), owner 4, at the point if its tile has no plant (0x70ae0). 4: F6's bomb. 10: player +0x6e7 += 1 (level). |
| 0x54cb0 | code | the cheat mode's typed code check (eax = the letters) | wc | verified | Called every turn (0x82865, eax = data 0x7fadc). Returns at once with the cheat bit (0x17661 bit 0x10) set. A key in lbInkey (0x9cbf0): a letter (ASCII 0xaa28, ' '..'z') shifts in at the front (+0); then for any key the 9 letters are compared (0x88843) with "EXANOMLAS" (data 0xdeb6, SALMONAXE backwards): a match sets the bit (0x54d6a) and plays a sound (data 0xdec0). Port `hotkeys.c` Numpad / clears the letters too. |
| 0x7fadc | data | the cheat mode's typed letters | char[9] + 0 | verified | The last 9 letters, newest first. |
| 0x13155 | code | the pause clock (call 0x863e0: eax x, edx y, ebx the sprite) | call | hooked | While runFlags 0x17660 bit 0x2 (paused; toggled by packet 31 at 0x833dc). x = (640 − leftEdge) / 2 + leftEdge (MapDisplay +0x1d, data 0x6cd8d), y = 240. Port `zoom.c` zoom_pause_clock: in a modern-mode level into the message layer, the middle of the map beside the panel. |
| 0x66a50 | code | Player::pPA_CREATE_A_CREATURE (packet 0x0c) | wc (eax = Player, edx = the packet) | verified | w0 species, w1 the building (table 0x63276), w2 1 = start / 0 = cancel. Start: geneComplete +0x36 = the cost (data 0x42e4 + 45 × species) >> the building's stage (+0x2e), origGeneComplete the same, speciMake the species; the cost's low bits come off the GOOP (+0x4a3 first, then +0x4a7). Cancel: the GOOP not yet used back (up to the room +0x5e6, the rest to +0x4a3), geneComplete 0. Port `queue.c` sends it for queued creatures. |
| 0x66570 / 0x66630 / 0x66750 / 0x66700 | code | pPA_MOVE_TO (0x03) / pPA_IFC_GO (0x05) / pPA_IFC_MOVE_GO (0x10) / pPA_IFC_ABORT_SPECIAL (0x15) | wc | verified (packets logged) | A specialist's orders. 0x03: w0 x, w1 y (map units, 256 a tile), w2 the PlSpec index. 0x05: w0 spec, w1 the action, w2 the target. 0x10: w0 spec, w1 low byte 0x0a build / 0x07 plant zone (high byte the plant), w2 high byte the building family, w3 x, +8 y. Port `queue.c` holds them back for the Shift + click queue. |
| 0x17472 | data | game turn counter (u32) | Advances once per game frame (from GWRecomp: guest 0x2F1472). The `GWPORT_FPS` log reports turns per second from it. |
| 0x174a3 | data | target game speed, turns per second (byte) | Field +0xB of the object at 0x17498. Default 63; the SALMONAXE cheat keys `[` / `]` step it by 1 through 0x4f80. The game loop throttle (0x827b6) compares turns/s against it. GWRecomp paces its simulation from it (guest 0x2F14A3). |
| 0x4f80 | code | set game speed (this = 0x17498, dl = turns/s) | wc | verified | Clamps to 10..100 and stores at +0xB (0x174a3). When the value was in range and the level interface (0x85e9a) is active, it plays a click whose pitch is value + 50. Called from the cheat keys at 0x12210 (`[`, −1) and 0x1222a (`]`, +1). |
| 0x827b6 | code | game loop speed throttle | inline | verified | Each frame: rate = turns × 100 / elapsed clock() centiseconds since a reference point; above the target (0x174a3) the delay grows by 2 ms, otherwise it shrinks by 2 (minimum 0); then `delay(ms)` (0x88c48). Port: the turbo key (F8, hotkeys.c) sets the target to 250 while held, else this throttle holds the game at 63 turns/s. Afterwards the loop runs the turn and increments the turn counter at 0x828af. |
| 0x88c48 | code | `delay(ms)` (Watcom, jumps to 0xaaaf4) | wc | verified | Busy-waits by polling int 21h AH=2Ch, using a calibration count at data 0xa142c. |
| 0x94dda | code | `clock()` (Watcom, jumps to 0xac1aa) | wc | verified | Centiseconds; used by the speed throttle. |
| 0x15818 | data | low-resolution (320x200) flag | When set, 0xc4a0/0xc560 return without doing anything. LbScreenSetup is called with mode 1. |

## Screen buffers and map display

| Offset | Obj | Name | Signature | Status | Notes |
|---|---|---|---|---|---|
| 0x14ca0 | data | `b_screen` | u8* | verified | Background (terrain) screen. Allocated at 0x82b71 as GraphicsScreenWidth × Height (GWPORT_WIDE patches this to a fixed W×H, `mov eax, W*H`). The save code (0x4bab0) uses it as scratch for its compression chunks. Copied whole to WScreen with a 0x4b000 (640×480) length at 0x590e and 0x5a561. It holds the side panel too: refreshes copy it back to WScreen. The port's zoom re-lays it when the canvas width changes. The port's water/GOOP effect (fx.c) compares the shown picture with it to find ground pixels. |
| 0x14c8c | data | terrain texture bank pointer (`*B32`) | u8* | verified | Set from the buffer pointer 0x14c88 before loads (0x58fd, 0x60e15, 0x73100, 0x84f0e). The level start (0x4d682..0x4d6b1) sprintfs "data\\b32%c.dat" with 'a' + the level's planet class (byte +0x1c5b, 0..3) and loads it here with 0x50d0: 256 x 640 texels (RNC method 1, 0x28000 bytes), 32 x 32 tiles, tile 0 the open sea. Port fx.c `green_sea` reads tile 0 to tell the green-sea worlds (B, C) from the teal ones (A, D). |
| 0xc440 | code | set W_SCREEN/B_SCREEN buffer sizes | wc | verified | size = mode 13 Width × Height × BitsPerPixel / 8 (lbScreenModeInfo[13] at 0x7d9a) → data 0x3578 (B_SCREEN) and 0x4078 (W_SCREEN). |
| 0x3554 / 0x4054 | data | setup-table records `*B_SCREEN` / `*W_SCREEN` | 44-byte records: name[28], ptr, ?, size, flags | verified | The pointer variables are 0x14ca0 (b_screen) and 0x9ca5c (lbDisplay.WScreen). Other records: `*VESA` (0x9f484, 0x100), `*SCRATCH`, data files. |
| 0x590e / 0x5a561 | code | b_screen → WScreen full copies | inline | verified | Fixed 0x4b000 (640×480) length. 0x590e is in IFCLevel::PlugIn (planet screen), 0x5a561 in the options pull-out. GWPORT_WIDE patches the length to W×H. |
| 0x5b4a | code | IFCLevel::PlugIn: clip window 0,0–639,479 (fields +0x920..+0x92c) | inline | verified | Planet/briefing screen (front end), not the in-game map. |
| 0x9340 | code | IFCLevel::calculate_clipping_window | wc | verified | Clamps the clip rectangle to 0..639 × 0..479. Planet screen. |
| 0x6c610 | code | `MapDisplay::Draw()` | wc (eax = MapDisplay*) | rewritten | ER `bio/src/mapdisp.cpp`, hooked in port `er_hooks.c`. Per frame: glassBuildingCounter (=3 while flags bit 1, else counts down); DrawRefreshColumns; center = find_mapxy(middle of the view); when scrollCount ≥ 2 FragCopyBScreenToWScreen + SelectAmbientSound + clear refresh_HR (columns 4..19 with the panel, else all) + RefreshFromBScreen, otherwise RefreshFromBScreen + StaticSetZones; cursor = find_mapxy(pointer); ptrG = &grid[cursor.y>>8 & 127][cursor.x>>8 & 127]; DrawMapSprites. Ends with a call to 0x54c90(0x1aa20), which has no effect and is left out. Port addition: outside 640×480 a still frame runs with scrollCount (+0x11d5) raised to 1 so DrawMapSprites draws every thing (the whole-view restore would otherwise wipe static sprites). Port: afterwards exports scroll, leftEdge, win (`map_fx_win_x/y`, the world position for fx.c's level-wide shore maps), the under-panel band and a frame count (`map_fx_*`) for fx.c and for zoom.c's in-between pictures (`zoom_tween`: the scroll change is the map's move between two frames). |
| 0x6c590 | code | `MapDisplay::DrawRefreshColumns()` | wc (eax = MapDisplay*) | rewritten | ER `bio/src/mapdisp.cpp`, hooked in port `er_hooks.c`. For columns (panel ? 4 : 0)..19 (now: up to the last screen column, through the overflow accessor) with refreshColumns[c] ≠ RC_NODRAW: DrawSingleColumn(c, refreshColumns[c]), then clears it. Ends with setup_vecs(WScreen, 0, 0, GraphicsScreenWidth, GraphicsScreenHeight). |
| 0xc600 | code | `MapDisplay::FragCopyBScreenToWScreen()` | wc (eax = MapDisplay*) | rewritten | ER `bio/src/mapdisp.cpp`, hooked in `er_hooks.c`. Copies the whole view from the b_screen torus to WScreen: scroll = start in the torus, other = size before the wrap (other.x columns, other.y rows); the torus spans x = leftEdge..pitch, y = 0..height. Pitch 640 and height 480 were hard-coded; the rewrite uses GraphicsScreenWidth/Height. Name from MAIN.MAP order (old 0x7bac0). |
| 0xcae0 | code | `MapDisplay::RefreshFromBScreen()` | wc (eax = MapDisplay*) | rewritten | ER `bio/src/mapdisp.cpp`, hooked in `er_hooks.c`. Walks refresh_HR (20×15): joins neighbouring dirty blocks of a row into runs (the 4 panel columns separately when leftEdge ≠ 0), counts each cell down (or clears it when IFCBase::fullCopyToVRAM is set) and copies the runs from b_screen (panel: same place; map: from the torus, split at both wraps). Outside 640×480 the rewrite does the cell bookkeeping and copies the whole view. Name from MAIN.MAP order (old 0x7c650; RefreshToVRAM follows 0x4c0 later in both builds: 0xcfa0). | | 0xc9c0 | code | full-screen dirty-cell restore b_screen → WScreen (640 pitch) | wc | verified | Walks refresh_HR (0x9cbf8) and copies dirty 32×32 cells at pitch 640 (0x5000 per cell row); clears cells or counts them down by IFCBase_fullCopyToVRAM (0x88a42). Called only by IFCLevel::Draw (0x77e1) and IFCOptions::Draw (0x5a70b), always at 640. GWRecomp 0x1C9C0 (parameterized there). Wide mode: copies the whole map view (FragCopy) plus the dirty panel cells (x < 128). |
| 0xc9c0 | code | full-screen dirty-cell restore b_screen → WScreen (640 pitch) | wc | verified | Walks refresh_HR (0x9cbf8) and copies dirty 32×32 cells at pitch 640 (0x5000 per cell row); clears the cells, or counts them down when IFCBase_fullCopyToVRAM (0x88a42) is set. Called only by IFCLevel::Draw (0x77e1) and IFCOptions::Draw (0x5a70b), always at 640. GWRecomp 0x1C9C0 (parameterized there). |
| 0x55c80 | code | `gw_find_mapxy(x, y, sx, sy)` | wc | verified | bioeng `find_mapxy(short*, short*, long, long)` (MAIN.MAP 0x5ea40): map coordinates (8.8) of screen pixel sx, sy. C name because EngineRewrite declares it as C++. |
| 0x55630 | code | `gw_mapxy_to_screenxy(sx, sy, x, y)` | wc (eax = SLONG* sx, edx = SLONG* sy, bx = map x, cx = map y, 8.8) | verified | Inverse of find_mapxy: screen pixel of a map point, relative to the view (leftEdge subtracted), with the ground height. The offset from Engine.BaseX/BaseY is a 16-bit value (`2x - 512 BaseX`, sar 1), so it wraps at +-64 tiles around the view's top-left tile. Callers: RegisterPoint, PutThingInBucket (0x68b6e), many more. Port `mapsprites.c` `project` (hook_wrap): outside 640x480 the camera moves to the canvas's middle tile for the call and the result is moved back, so the wrap is centred on the view (the link stub for EngineRewrite enters at 0x55630, so it goes through the wrapper too). |
| 0x55810 | code | `base_mapxy_to_screenxy(sx, sy, x, y)` | wc (as 0x55630) | verified | The same without the ground height. Same port wrapper. |
| 0x2d220 | code | PlSpec::Damage(SLONG, Thing*) | wc, vtable 0x12060 slot 13 | verified | Returns 0 in mode (+0x55) 3 or 4. Strength is Specialist +0x1a (spec at +0xc0); attacker kept at +0x7b. When the strength runs out: mode 4 (dying), animation reset (+0x1b = 0, +0x1c = 1, +0x1d = 0), +0x71 bit 4; the strength itself is not lowered. |
| 0x392c0 | code | Creature::Kill(cause) | wc: eax creature, dl cause (4 from lifespan/starvation, else the attacker's +0x18), ebx 0 | verified | Sets state +0x5e = 0x18 (dying), calls 0x39170, starts the death effect (0x47ab0); the corpse stays in state 0x19/0x1a. Its caller 0x3a5d0 first skips dead (vtable +0x68), state 0xf and 0x13: calling it on those crashes later in the animation step 0x55330 (null table). Debug `kill creature`. |
| 0x3a5d0 | code | Creature lifespan step | wc | verified | Counts life +0x66 down; at 0 calls Creature::Kill(c, 4, 0). |
| 0x38310 | code | Creature::Damage | wc, vtable 0x11d04 slot 13 | partly | A hit of 30000 did not kill (rand / state checks); use 0x392c0. |
| 0x46fb0 | code | Plant::Damage(amount) | wc: eax plant, dx amount | verified | Returns at once if dead (vtable +0x68); health +0x2c -= amount; then Plant::Die if dead. Not in the vtable (slot 13 of 0x11ea4 is the stub 0x68370). Debug `kill plant`. |
| 0x46e30 | code | Plant::Die() | wc | verified | Felling over several updates: +0x2e bit 0x80, +0x19 += 6, timer +0x30 counts down by 4 (also called from the plant update 0x475d8). |
| 0x29670 | code | Building::Damage(amount, Thing*) | wc, vtable 0x11dfc slot 13: eax building, edx amount, ebx attacker | verified | Health s16 +0x2b, type +0x2d; a deadly hit blows the building up (neighbours take damage). Debug `kill building`. |
| 0x198ef | data | TopoMorpher (bio.topoMorpher) | TopoGrid[25] of 176 bytes + numTopos byte at +0x1130 (0x1aa1f) | verified | TopoGrid (GWRecomp topo.hpp): +0 topLeft XY, +4 bottomRight, +8 width, +9 height, +10 deviation, +12 timer (-1 = free), +14 alts[9][9]. The terrain morphs of craters and flattening. |
| 0x53b60 | code | TopoMorpher::Update() | wc: eax morpher | patched | Runs the first numTopos running grids (0x53770 each); a finished one: timer -1, count down (0x53baa). Port `gamefix.c` recounts numTopos first. |
| 0x53b00 | code | TopoMorpher create (slot finder) | wc | verified | Refuses at numTopos >= 25; counts up, takes the first grid with timer -1, then 0x52b60. |
| 0x53770 | code | TopoGrid::Update() | wc: eax grid | verified | Moves each tile's height (+2) toward alts by the deviation step through 0x71c90 (set height; refreshes the map, 0x716c0). |
| 0x35aa0 | code | TopoMorpher::AbortTopoGrid(idx) | wc: eax morpher, dl idx | verified | Frees the grid and counts down without checking it was running (bug, see 0x53b60). Also inline at 0x2f21c and 0x30836 (job aborts, the grid index at the job +0xe). |
| 0x71c90 | code | set tile height | wc: eax tile*, edx height | verified | Writes GridTile +2 (negative -> 0), refreshes (0x6a350, 0x716c0). |
| 0x11dfc | data | Building vtable | | verified | Stored at 0x857d0. Others: 0x11d04 creature (0x59cc3), 0x11ea4 plant (0x857c0), 0x12060 PlSpec, 0x121e4 / 0x1228c / 0x122fc / 0x123bc (0x85873..0x85923). |
| 0x34570 | code | PlSpec::Update() | wc, vtable 0x12060 slot 25 | verified | Regains 1 strength every 256 turns (128 for race 2) while below the maximum, in every mode (0x345e6). Mode switch at 0x34a31 (table 0x3450c, mode - 1); mode 4 (0x34a60) removes the specialist when the death animation reaches its last frame. |
| 0x4af0b | code | the turn's call of Computer::Update (0x1c8a0, eax = &computers[i]) | call | patched (debug) | Loop at 0x4aedd over the players (count 0x17480) whose byte +2 is set (a computer player). computers[] at data 0x82c8c, 0x6be bytes each (GWRecomp computer.hpp, sizeof 1726). Port debug `ai off` turns the call into a 5-byte nop. |
| 0x271e0 | code | `ShieldScan::BounceThingOffShield(MovingThing*, BBOOL)` (eax scan, edx thing, bl flag) | wc | verified | Called by the shield's scan 0x27480 at 0x27669 (an enemy's creature / specialist crossing the edge; then damaged) and 0x2780e (other things that bounce). Pushes the thing back from the shield, adds to the shield's hit count (+0x3f of +0x29), effect 0x41, Thing::Sound LASHIELD.WAV (13) volume 0x7f pitch 0x4b at 0x27442. Name from EngineRewrite scanadv.hpp / symbols_v11.csv. |
| 0x27480 | code | the shield's scan of the things in its range | wc (eax = scan) | verified | Distance to each thing against the range (+0x2d of the shield); when a thing's inside / outside changes (it crosses the edge): your own or an ally's (player +0x6e5 bits) passes with effect 0x41 (EF_SHIELDHITARC) and LASDOWN2.WAV (14) at pitch 0x4b, volume 0x7f: 0x275af / 0x27643 / 0x276bb / 0x27852 (the volume pushes; branches for kind 3, 1, 8 and others); an enemy's is pushed back (0x271e0) and damaged (vtable +0x34). Port `sound.c`: volume 0x40. |
| 0x73bf0 | code | Effect creation (eax = effect type, edx = XY, ...) | wc | verified | Switch on the type at 0x73f60 (table 0x73ad4, types 0..0x45, EngineRewrite effectstat.hpp EffectType); case 11 EF_LASER plays LASDOWN2.WAV (14) at pitch 100 (0x7413e). |
| 0x276ec | code | shield scan: the effect branch (esi = effect) | inline | patched | Reached for TT_EFFECT only (kind table 0x27454: 1 / 3 / 8 -> 0x27499, 5 -> 0x276ec). Bounce flag = (IsMovable (vtable +8) or +0x45 in {0xb, 0x24, 0x43}) and +0x45 not in {6, 0x20, 0x1a}; on crossing: 0xb / 0xd destroyed (effect 5, 0x74f10), bounce -> 0x271e0, else (0x31) pass with LASDOWN2. Port gamefix.c: dragged plants (0x24, 0x43) skip to 0x27514. |
| 0x90fe0 (detail) | code | PlaySample: rate and pitch | | verified | AIL_set_sample_playback_rate(base 0xa06e4 * pitch / 100) at 0x91260, after AIL_start_sample (0x9127f) SampleInfo +0x12 = sample number, +8 = pitch, +4 / +0xa. Port sound.c window_for reads them. |
| 0x2c27b | code | random shield crackle | inline | verified | When the thing's +0x3d is at least 0xbe, 1 turn in 100: effect 4 / 5 (0x795b0) and SHIELD.WAV (62) at volume 0x7f, pitch 100 (0x2c2e7). |
| 0x44dd0 | code | `Creature::ActionOn(Thing*, u8, u8)`: the creature's order on a thing (eax creature, edx target, bl Ctrl held, ecx 0 alone / 1 group) | wc, returns s8 | verified | 0 none; 6 help an upgrade (only while the engineer upgrades), ... Callers: the creature pad 0x5e5ae (then packet 0x17), GroupSelect::ActionOn 0xde46, AssignTargetToGroup 0xeb39. Port `input.c` group_orders, debug `groupact`. |
| 0x2d470 | code | `PlSpec::ActionOn(Thing*, u8, u8, u8)`: the specialist's map action on a thing (eax spec, edx target, bl list row armed, ecx Ctrl; stack 0) | wc, ret 4, returns s8 | verified | The value in 0x85aa4; the map action pad 0x5d490. Port `input.c` group_orders. |
| 0xeaf0 | code | GroupSelect::AssignTargetToGroup (eax target, edx s16 list, ebx count, cl spec bits; stack player, action) | wc, ret 8 | verified | Orders the creatures whose 0x44dd0 answer equals the action (0x672a0), the specialists walk to the target (packet 3 via 0x66570). From the group packet handler 0x67090 (sub 1; sub 0 0xe9e0 AssignXYToGroup, 2 0xec20). |
| 0x672a0 | code | packet 0x17 handler: a creature's order on a thing | wc (eax player, edx packet) | verified | +0 creature, +2 target kind, +4 target, +6 order. Written by the creature pad at 0x5e67f. |
| 0x5d21c | code | map action pad: packet per specialist class (jump table, 4 entries) | table | verified | 0x5d6a2 engineer (1 -> packet 5 0x10b, 4 -> 0x40a, target << 8 at +4), 0x5d7b2 botanist (zones), 0x5db05 geneticist (8 -> 3, 9 -> 0x103; +4 target, +6 kind), 0x5d922 ranger (10 list, else ((a - 10) << 8) | 3). Action 0xe (any class) 0x5d51a: 0xe00, +4 target << 8 | kind. |
| 0xdc50 | code | `GroupSelect::ActionOn(Thing*, BBOOL)` | wc (eax group, edx target, bl flag) | verified | Picks the group's one action by the target's kind and owner (enemy creature / specialist / building, plant), then returns it if some member's Creature::ActionOn (0x44dd0, ecx 1) gives the same, else 0xff. Names from EngineRewrite grouppad.hpp / symbols_v11.csv. |
| 0xe950 | code | `GroupSelect::AssignXYToTeam(XY, u8, u8)` | wc | verified | For each set specialist bit: packet 3 (XY from 0x4f190, PlSpec index) run at once with 0x66570. |
| 0xe9e0 | code | `GroupSelect::AssignXYToGroup(XY, SWORD*, SWORD, u8, u8)` | wc, ret 4 | verified | Sets the group's target flag (0x85e1d bit 3), moves each living creature (0x3a470), then the specialists as AssignXYToTeam. Group packet sub 0. |
| 0xec20 | code | `GroupSelect::SwitchOffGroup(SWORD*, SWORD, u8, u8)` | wc | verified | Clears each listed creature's +0x78. Group packet sub 2. |
| 0x67090 | code | group packet handler | wc (eax player, edx packet) | verified | Fetches the member list (0x83b40, +6 count), then by +0: 0 AssignXYToGroup, 1 AssignTargetToGroup (+2 kind, +4 target, +8 action / spec bits), 2 SwitchOffGroup. |
| 0x157fc | data | the group packet's creature list (s16 *) | ptr | verified | Set by the senders of 0x12 (0x1178b band list IFCPls +0x2c6, 0x5c079 / 0x5c13b GroupSelect +4) and of 0x16 (0xdbc0); read by 0x83b40 when the packet is handled (count = w3). Port `queue.c` points it at a one-entry list for a released creature order. |
| 0x83b40 | code | copy the group packet's member list | wc: eax packet, edx buffer, ebx bytes, cl player | verified | Local / no network: from *0x157fc; network: the player's data from the turn (0x9bdd8), ours sent with 0x9bd24. |
| 0x671d0 | code | pPA packet 0x11 (SET_SENTINEL_ZONE): a lone creature's move | wc (eax player, edx packet) | verified (packets logged) | w0 the creature, w1 x, w2 y. Port `queue.c` creature queue. |
| 0x677a0 | code | pPA packet 0x19 (CREATURE_ACTION) | wc | verified | w0 the creature; w1 0 and an order (+0x78) set: 0x39170, flags &= ~0x10, +0x78 = 0 (drops its order). |
| 0x3a470 | code | a creature's move order to a place (eax creature, edx XY) | wc | verified | state +0x5e = 0 (0x39170 first), memory +0x6e / turf +0x72 = XY, flags +0x60 \|= 0x8008 (+ 0x10 and cua +0x78 = 7 if not player 4). Bit 0x8000 stays until it arrives (logged): the port's busy test. |
| 0x66570 | code | runs a type 3 packet: a specialist walks to an XY | wc (eax player, edx packet) | verified | +0 XY, +4 PlSpec index. Called by AssignXYToTeam / AssignTargetToGroup with a packet they build. |
| 0x5e480 | code | `CreaturePad::Update(short)` | wc (eax pad) | verified | At 0x5e5ae asks Creature::ActionOn(creature, hover, Ctrl, 0) into pad +0x19; a left press with an order writes packet 0x17 (0x5e67f). |
| 0x5d230 | code | `WindowPad::Update(short)`: the specialist's map action pad (object 0x85a87) | wc (eax pad, edx gadget) | verified | Gadget 5 (the map): PlSpec::ActionOn into +0x1d (0x5d490), the pointer, and on a left press the order packet (class jump table 0x5d21c). Name from symbols_v11.csv; WindowPad (EngineRewrite pads.hpp, 49 bytes) fits the fields. |
| 0x5b290 | code | set the pointer animation row (dl = row, -1 = the arrow) | wc | verified | Row = table *0x8590c + row * 10 into 0x17450 (POINTER_ANIM), resets the frame (0x17449..0x1744b) and the hotspot (0x55440); -1 resets via 0x656c0. |
| 0x83010 | code | the turn's packets: exchange (net games only, 0x82b90) and process_packets (0x83136) | wc | verified | Called each turn at 0x8289b; process_packets runs each player's record (0x67b10) and then clears its action (+0x0a, 0x83162). |
| 0x4ae60 | code | start of the turn's input: clears our turn record (0x179c0 + player * 13) | wc | verified | Called at 0x82896, before the UI writes the turn's packet and 0x83010 sends it. |
| 0x8289b | code | the turn's call of 0x83010 (exchange + process_packets) | call | hooked | After 0x4ae60 (clears our turn record) and the UI. Port `input.c` modern_turn: one queued group order a turn into our record when it is empty. |
| 0x85bb6 | data | GroupSelect (the box group) | 0x26e+ bytes | verified | v1.1 offsets (GWRecomp grouppad.hpp shifted): +4 s16 x 300 the creatures' thing indices (Thing +0xf), +0x25c..+0x262 the box corners, +0x264 (0x85e1a) u16 count, +0x266 number of specialists, +0x267 flags (bit 0 dragging), +0x26d bit per specialist slot (player +4 + i). GroupSelectThings 0xe1e0 (a lone creature becomes the single selection), RemoveIdxFromGroup 0xe170, GroupSelect::Update 0xde60; on a group 0x1145d opens the GroupPad (data 0x85b93) with 0x5bca0. Port `input.c` (modern orders), debug `group`. |
| 0x85aa4 | data | the map action under the pointer (map action object 0x85a87 +0x1d) | s8 | verified | For the selected specialist: -1 none, 6 place a plant zone, 8 attack / research a creature, 9 heal / research one of yours, 10 a ranger order; 0 with nothing selected; not reset on deselection. Pointer animation = table 0x4298[action]. Port `input.c` modern orders, debug `mapact`. |
| 0x17450 | data | the current pointer animation | ptr | verified | A row of the table at *0x8590c (10 bytes each); 0 = the default arrow. Set at 0x5dc3b and others. |
| 0x66700 | code | computer player: order to a specialist (reset to mode 1) | wc (edx = ThingIDX* of the PlSpec) | patched | Clears bit 0 of newMode (+0x57), calls 0x2f1c0(pls, 1), sets mode 1, +0x68 = 0. Callers 0x182f5..0x1971d and 0x24654 (computer player). Port `gamefix.c`: ignored while the mode is 3 or 4 (a dying specialist never finished dying). |
| 0x622d6 | data | PlSpec table | PlSpec[], 200 bytes each | verified | mode +0x55 (1 idle, 8 walking to an order, 9 at work on it, 3 / 4 dying), saveMode +0x56, newMode +0x57, spec +0xc0; see EngineRewrite `plspec.hpp`; vtable 0x12060. |
| 0x6c8f0 | code | `gw_FlatMap_UpdateGridTile(fm, tile)` | wc (eax = FlatMap* = md+0x21, edx = GridTile*) | verified | FlatMap::UpdateGridTile: updates the minimap for one grid tile. Called by RegisterPoint. |
| 0x6ccd0 | code | `gw_IsoMapBuffer_UpdateXY(im, xy)` | wc (eax = IsoMapBuffer* = md+0x27, edx = XY packed) | verified | IsoMapBuffer::UpdateXY. Called by RegisterPoint. |
| 0x6cb80 | code | `IsoMapBuffer::ReDraw()` | wc (eax = IsoMapBuffer*) | verified | Fills the 88×89 PixBuffer (stride 88) from the FlatMap (128×128, data at PixBuffer+0x28) for mx, my 0..99 with abs(mx − my) ≤ 50: px = mx − my + 43, py = my + (mx − my)/2 − 6; the box corners are never written. Called from 0x135b0 (panel draw) when MapDisplay flags bit 0x20 (RegisterPoint) or byte 0x6df45 ≥ 2, and from Init (0x6cb64). PixBuffer: x, y, w, h words at +0 (50, 19, 88, 89). The port's zoom.c counts this box as panel in the GUI-layer mask. |
| 0x6cd80 | code | `IsoMapBuffer::ProjectPixelOnWScreen(XY, UBYTE colour)` | wc (eax = IsoMapBuffer* = md+0x27, edx = XY packed, bl = colour) | rewritten | ER `bio/src/map.cpp`, hooked in `er_hooks.c` (RadarDot). Plots one radar dot on WScreen at pixBuffer x/y + the iso projection of (XY>>8 − topX/topY) & 0x7f. The original multiplies the row by a constant 640; the rewrite uses GraphicsScreenWidth (wide mode). |
| 0x6a1c0 | code | `MapDisplay::RegisterPoint(XY, SBYTE side)` → BBOOL | wc (eax = MapDisplay*, edx = XY packed, bl = side) | rewritten | ER `bio/src/mapdisp.cpp`, hooked in `er_hooks.c` (66 callers). A changed map point in view (0 ≤ sx < 640 − leftEdge, 0 ≤ sy < 480; now the screen size) raises refreshColumns to RC_FLAGS for the column left of it (side ≤ 0) and/or its own (side ≥ 0, clamped to 19; now the last screen column). Then sets flags bit 0x20 and, when the FlatMap is valid, updates the minimap tile and the iso map. Returns whether a column was flagged. |
| 0x6cf90 | code | `MapDisplay::SetRefreshColumn(col, kind)` | wc | rewritten | No callers in v1.1 (the game inlines it). ER body: refreshColumns[col] = max(current, kind), through the wide-screen column accessor. |
| 0x68523 / 0x68721 / 0x688d3 / 0x69d17 | code | refreshColumns fills | `memset(md+0x11bd, 2, 20)` → 0x86c10 | hooked | The last one is in ForceRedraw. The port retargets these calls (`hook_call`) to `er_FillRefreshColumns` in `er_hooks.c`: the same memset, then ER `MapDisplay_FillRefreshColumns` fills the columns past 20 kept for wider screens. These and DrawSingleColumn/DrawRefreshColumns/Draw/DrawLeft/RightColumn/RegisterPoint/SetRefreshColumn are every code reference to +0x11bd in v1.1. |
| 0x46b60 | code | Plant::Create(type, owner, XY) | wc | verified | Refuses (returns 0) when the plant count (s16 at data 0x1af7a) is 512 or more; takes the first free entry of the table at data 0x5c0d6 (49 bytes each, byte +6 = in use). |
| 0x1af7a | data | plant count | s16 | verified | Compared with 0x200 in Plant::Create. |
| 0x47301 | code | Plant::Update seeding test | edi = plant, ebp = species entry | verified | age (+0x2f) % seedTime (species +0x18) → edx; `test edx,edx; jne 0x475a0` at 0x47312 skips. Port `balance.c` (gf_plant_seed_thunk) refuses some seedings from 256 plants. Then `range` (+0x19) random steps and Plant::Create at 0x47588. |
| 0x3353d | code | a botanist plants (Plant::Create call) | - | verified | The botanists' own path, not the plants' spread: the balance leaves it alone. |
| 0x1747e | data | game random seed | u16 | verified | seed = seed × 0xe62d, value seed >> 8 (as at 0x47367); the counter at data 0x17476 goes up by 1 per draw. Same on every machine of a network game. |
| 0x8595f | data | side panel list (specialist orders) | struct | verified | +0 PlSpec*, +4 list mode (0 buildings, 1 plants, 2 ranger herd modes), +9 + mode picked row (-1 none), +0xc + i item (building family 0..13, see 0x4a7c; plant species ...), +0x2c + i disabled, +0x4c count, +0x4d saved md+0x1f, +0x50 bit 0 placement armed. Setup 0xf660 (on selection, from 0x5c3de), click handler 0xff5f, job start 0xfb10 / job end 0xfb90, picked item 0xfbc0. |
| 0x18123 | data | the local player's level byte (player +0x6e7, players at 0x17a3c) | s8 | verified | Campaign level − 1, 0..24 (LEVELS\hdrco1..25.dat). Sets the buildings on offer (the tech level). The win adds 1 (0x6238d); the briefing loads data\levscr0N with N = level / 6 + 1 (0x5a25) and the header through 0x5280 (level + 1; "Invalid" title at data 0xd6d5 when it fails). AI players get theirs + a table value, capped at 24 (0x61cb4). Cheat: mission screen S / Shift+S at 0x7a74 / 0x7a5f, in-level raise packet at 0x66c2c. Port `gamefix.c` caps all three to 0..24. Port `techlevel.c`: while a level runs the local byte is the tech level only; the campaign level is kept apart, written by Game::Save and used by the win's store (0x623a1). |
| 0x4c350 | code | BioGame save (eax = game, edx = path, bl = 0) | wc | verified | Wrapped by port `gamefix.c` (tech level): the level byte holds the campaign level for the call. |
| 0x623a1 | code | the win: level byte = level + 1 (mov %dh, 0x18123(%eax)) | patch | verified | Port `gamefix.c` (gf_win_thunk): campaign level + 1 while a level runs. |
| 0x5280 | code | load a level header (eax = dest, dl = level + 1, bl = 1 conquest) | wc | verified | sprintf "LEVELS\\hdrc%c%d.dat" (data 0xd690; 'u' for bl = 1, else 'o'), reads 0x2bb bytes; al = 0 when missing. |
| 0x859d6 | data | LabPad (the gene buildings' side panel) | struct | verified | GWRecomp labpad.hpp layout: +0 vbptr (vbtable data 0x11df4: 0, 0x8d), +4 the building, +8 makeStatus, +0x1d the stats text, +0x62 listPosition; the MainInterfacePad part at +0x8d (vtable at +6: data 0x11dc4). Shown when data 0x859bc (the current pad's base part) = 0x859d6 + 0x8d. |
| 0x58380 | code | LabPad::Update (eax = pad, dx = gadget) | wc | verified | Gadgets 7..10 (jump table 0x58370): 8 the red make button (acts on release when makeStatus ≥ 2, which a hover sets; writes packet type 0xc into *0x157f4: species, 1, building), 9 / 10 the list's left / right arrows, 7 another (packet 0x14). Mouse state data 0x9f49c: 0x8001 held, 0x8 released. Called through the thunk 0x59d00 every turn while the pad is shown. Port `buildkeys.c` wraps it for Space / the wheel. |
| 0x59c10 | code | LabPad::Draw | wc | verified | Calls 0x59530, 0x58ee0, 0x5b5c0 and two sprite draws 0x88fb0. Reached through the thunk 0x59cf0 (vtable 0x11dc4 slot 2, the MainInterfacePad part's vtable). |
| 0x11dc4 + 8 | data | LabPad's vtable, slot 2 (draw thunk 0x59cf0) | vtable slot | hooked | Port `queue.c` queue_lab_draw: the game's draw, then the building's creature count (growing + queued) in yellow at GUI 98 (right), 316 in the "80%" font. |
| 0x59b37 | code | the creature window's "80%" (call 0x5f120) | call | verified | Font state 0x86bbc, x = 0x41 − its width (0x5ef70), y = 0x26 in the pad's graphics window; on screen GUI about 64..80, 316..322. |
| 0x4a7c | data | building family → help topics | u8[14][3] | verified | the help topic of each stage (tiers 1..3, 0 none) of the 14 building families: 0 Gene Pod, 1 Stunner Turret, 2 Pulper, 3 First Stage Distributor, 4 Recycling Plant, 5 Landing Pad, 6 Photon Processor, 7 Ethereal Detector, 8 Rotator, 9 Fusion Battery, 10 Tech Facility, 11 Extractor, 12 Shield Generator, 13 GOOP Vat. Topic k's title / text pointers are at 0x15148 + 8 (k - 1) (filled at run time). The engineer's list (0x8595f) holds families; the building it builds is the first stage. |
| 0xfd40 | code | side panel order list gadget handler | wc: eax list, edx event | verified | Every frame: the slide (+0x4e += +0x4f, 10 = open), the disabled flags. Events: 0x13 / 0x14 the scroll arrows (with button flag 0x9f49c & 8), 0x15 a click on the row under the pointer y ((0x9f4a4 - 216) / 32 + first row, 0xff5f). Port `buildkeys.c` calls it with 0x15 and a set pointer y for the building shortcuts. |
| 0x9f4a4 | data | pointer y (GUI coordinates) | s16 | verified | Read by the list click (0xff5f). |
| 0x85a87 | data | map action object | struct | verified | +4 the selected specialist, +0x14 = &0x8595f, +0x1d the action under the pointer from 0x2d470 (6 = place a botanist zone; -1 none), +0x1e. Its update (0x5d439..) sends the action's packet on a click (zone: type 0x10, 0x5d5d8). |
| 0x2d470 | code | map action chooser (eax = specialist, edx = thing under the pointer, bl = "a row is picked and not busy", cl = Ctrl) | wc + 1 stack arg, ret 4 | verified | Botanist over bare ground with seeds (0x2d8be): action 6 unless go and submode 1 (0x2d8c9) -> none. Port `gamefix.c` hooks 0x2d8c9 (a new plant picked during a job gets action 6). |
| 0x5d474 | code | "row picked and not busy" test in the map action | cmpb $0,0x1743c; jne | patched | Port `gamefix.c` (`gf_plant_busy_thunk`): a busy botanist with a different plant picked and placement armed counts as not busy. With Shift held on your specialist: not busy (queue.c). |
| 0x5d32e | code | the building footprint's "not busy" test in the map action pad | cmpb $0,0x1743c; jne 0x5d369 | patched | An engineer (class 0) with a row picked and not busy gets the footprint (MapDisplay 0x6cd8c bit 0x40). Port `queue.c` (qj_footprint): not busy with Shift held on your specialist. |
| 0x5c490 | code | the specialist pad's draw (map action object 0x85a87) | wc (eax pad) | verified | Called through the thunk 0x3860 (eax -= [eax - 4]) in the base part's vtable 0x11bc0 slot 2 (0x11bc8); 0x11be0 also holds 0x5c490 but is not the slot used. Engineer, action 0, not busy: the ghost 0x5caa0. Port `queue.c` wrapped the slot (queued builds' ghosts) until v0.9.53; they are now drawn after the map (`queue_map_lines`). |
| 0x5c4d2 | code | the pad draw's "not busy" test before the building ghost | cmpb $0,0x1743c; jne 0x5c76b | patched | Port `queue.c` (qj_ghost): with Shift held on your own specialist, not busy, so a busy engineer shows the ghost (the pointer is hidden while a building is armed, 0x5db5e). |
| 0x5caa0 | code | the building ghost at the pointer | wc (eax pad) | verified | The picked family (0xfbc0), the snapped position 0x50550(&0x6cd7c, size), the colour (0x86a4d / 0x86a4e can't / 0x86a51), the footprint 0x5c780, range rings 0x6c060, the power buildings' bolts (0x28080 loop). |
| 0x5c780 | code | building footprint on the map | wc: edx position (x \| y << 16, snapped), bl size (0x4aa8[family]: 1..3), cl colour; eax unused | verified | Tiles drawn straight into the frame with 0x6bc40 (MapDisplay 0x6cd70: 0x55630 corners, 0xd19c0 triangles, data 0x2e24 colour, 0x2e25 mode). Port `queue.c`: queued builds' ghosts. |
| 0x50550 | code | snap a map position to a building's grid | wc: eax &position (x, y s16), dl size; returns x \| y << 16 | verified | Used for the build packet's w3 / +8 (0x5d5fa) and the ghost. |
| 0x3860 | code | thunk: eax -= [eax - 4], jmp 0x5c490 | thunk | verified | In vtable slot 0x11bc8. |
| 0x6bd80 | code | animated sprite line between two map positions (the power link) | wc: eax MapDisplay, edx from, ebx to (x \| y << 16), ecx step (0x80); stack sprite, state (0 = plain; else +1 byte picks the frame); ret 8 | verified | Stops when the sign of either distance changes: a 0 on one axis draws nothing. Port `queue.c` queue lines (sprite *0x1568c + 0x14a). |
| 0x6c060 | code | ring of sprites around a map position (range rings) | wc: eax MapDisplay, edx centre, ebx radius, ecx 6; 3 stack | verified (by call sites) | Pad draw 0x5c5d5 / 0x5c6d9, the ghost's ranges. |
| 0x2d65d | code | the map action chooser's engineer case, no target, armed | cmpb $0,0x82(%eax) | patched | A job (+0x82) in submode (+0x7e) 0 = no action (0x2db45), else 0 build (0x2d672). Chooser jump table 0x2d460 by class: 0x2d651 engineer, 0x2d8b2 botanist (on a plant: 7 with Ctrl, 5 gather with seeds < 40, no busy test), 0x2d99b geneticist, 0x2d925 ranger. Port `queue.c` (qj_engineer): the build action with Shift. |
| 0x68ef4 | code | the pointer's thing in the map sprites' hover pick: the Shift test | cmpb $0,0x9cb1a | patched | With Shift only a thing of another player you are not allied with (Player +0x6e5 bit) is picked (0x690b8), for the alliance key (0x1270c: packet 0x22 with the selected thing's owner, network games). Port `queue.c` (qj_hover): skipped always (v0.9.52; other players' things are still picked, so the alliance key's Shift + click works). |
| 0x1743c | data | selected specialist has a job | u8 | verified | Set at selection (copy of go, 0x5c34c), 1 when a job starts (0x5dd50, from the target setter 0x2ecee), 0 when it ends (0x5dd90, from 0x2f321 in the special abort; not while newMode bit 0 is set). |
| 0x69f0 | data | planetside gadget 27 flags (the order list area x 79, y 216, 32 x 128) | u16 | verified | Bit 0 locks the list (clicks ignored). Set in 0xf660 / 0xfb10 while the specialist has a job, except a ranger without a submode. Port `gamefix.c` clears it for a botanist's plant list. Port `queue.c` (queue_poll) clears it while Shift is held on your engineer's building list, and sets it back. |
| 0xf660 / 0xfb10 | code | panel list setup (eax = list, edx = specialist) / job started (eax = list) | wc | patched | hook_wrap in `gamefix.c` (`plant_list_unlock`). |
| 0xffd8 | code | list click: a click on the picked row unpicks it | mov $-1, eax | patched | Port `gamefix.c` (`gf_ownrow_thunk`): not on a busy botanist's own plant (leaves by 0x10204). With Shift held on your specialist the row stays picked (armed again; thunk result 2). |
| 0x66750 | code | packet 0x10 handler (place a zone) | wc | verified | Sets newMode bit 0, aborts the job (0x2f1c0) if go, submode = high byte of +2, target from +4 / +6 / +8, then the target setter. |
| 0x63276 | data | Building table | Building, 67 bytes x 256 | verified | Gene buildings (pPA_CREATE_A_CREATURE 0x66a50): speciMake +0x33, origGeneComplete +0x34 (s16), geneComplete +0x36 (s32, > 0 while a creature grows), creatureMade +0x3a; the make button also tests +0x1b and flags +0x31 (bit 1 built, 0x40 / 0x100 not). ttype +6 = 4, owner +24, BuildingType +45 (GWRecomp building.hpp). Table bases follow ThingIDX's switch at 0x47960 (types 4..8). Port `debugcmd.c` `list`. |
| 0x67576 | data | Effect table | Effect, 81 bytes x 200 | verified | ttype 5. |
| 0x6b4be | data | Event table | Event, 49 bytes x 32 | verified | ttype 6, EventType +39. |
| 0x6bade | data | Drone table | Drone, 97 bytes x 32 | verified | ttype 7, DroneType +85. |
| 0x6c6fe | data | Ethereal table | Ethereal, 102 bytes x 16 | verified | ttype 8 (Ethereal::InitArray 0x10 clears 16 entries). Its type byte +85 read 2 in slot 6, not saucer/putt: the v1.1 layout may differ from GWRecomp here. |
| 0x17434 | data | the selection | Thing * (0 = none) | verified | Read by the planetside key handler (0x11838). Port `debugcmd.c` `list` names it. |
| 0x17a3f / 0x17a40 | data | Player +3 / +4.. | s8 count, s8 PlSpec indices | verified | The player's specialists in panel order, i.e. the order they were picked or set by the level. Number key k (scancodes 2..6, handled at 0x12d60.. in the planetside update's key switch 0x117c2 on lbInkey) selects PlSpec +4 + k − 1; pressed again (panel row 0x31 == k − 1) it centres on him (0x68810). Only keys 1..5. |
| 0x14e00 / 0x14eac / 0x14ed8 / 0x14f80 / 0x14fe8 | data | text pointer tables | char *[] | verified | Filled from text.dat. Specialist first names (43) / classes (Engineer, Botanist, Geneticist, Ranger), races (Earthling, Saurian, Bohemian, Schnozzoid), Ability, Resolve, Health / building types (42) / creature species (25) / panel order texts. Port `debugcmd.c` uses them for names. |
| 0xe2d5 / 0xd8fa | data | cheat-mode debug formats | char[] | verified | Top line `%cTurn=%d  (%d,%d) (T:%d) (#s=%d)(#p=%d(lp=%d))(%d/%d)` (0x7371f: runFlags bit 4, turn, Engine.BaseX/Y, level byte, 0x6e045, players 0x17480, local player); D held: `g=%d e=%d %c` + `(%d,%d) o=0x%X a=%d(sea=%d), s=0x%x n=(%d,%d,%d))` (0x13372: s16 0x19685, s16 0x1af7c, the tile under the pointer md+0xc/+0xe in 1/256 tiles). |
| 0x36c90 | code | `Creature::Create(owner, species, XY, cl, parent)` | wc + 1 stack arg, ret 4 | verified | Port `debugcmd.c` `spawn creature` (wc_call5): a creature appears at the tile with the species' base bars. |
| 0x4c350 | code | BioGame save (eax = game 0x17a28, edx = path, bl = 0) | wc | verified | Called by IFCOptions::Update's Save (0x5ab71) after 0x944d0 puts the HD folder (0x174b1) in front of `save\saveN.sav` (in *0x14ca8). Port `debugcmd.c` `save`. |
| 0x5c0d6 | data | plant table | Plant[512], 49 bytes | verified | Scanned by Plant::Create for a free entry (+6 == 0). |
| 0x355a0 | code | FarmerPlantingScan::PerGrid | wc | guessed | The botanist's per-tile planting test (MAIN.MAP name, symbols_v11.csv). |
| 0x1af86 | data | `gw_grid` | GridTile[128][128], 14 bytes each | verified | bio.grid. +2 Alt (s16); +11 coast; +12 explored (63); +13 GOOP: 1 = none, odd values above 1 = GOOP on the tile (minerals; plants leave some). Port fx.c reads +13 for the GOOP shine. The EngineRewrite BioGame layout puts it at bio + 13518, which does not match v1.1 yet (players are at 0x17a3c, Player = 0x70d bytes). |
| 0x17431 | data | local player index | u8 | verified | Used as `players + n * 0x70d` in about 175 places. |
| 0x17a3c + 0x4a7 / 0x4a3 / 0x5e6 | data | Player GOOP (u32) / GOOP come in (u32) / GOOP room (u32) | int | verified | +0x4a7: the panel's GOOP and the cheat overlay's G0 (0x73690); never above +0x5e6, the stores' room (2800 on slot 7: a higher value is cut back within a turn). +0x4a3: the level's start GOOP (0x61be1), F10's 100, a full store's overflow (0x66bb7). Debug command `goop`. |
| 0x17a3c | data | `players` | Player[], 0x70d bytes each | verified | TheBase at +0x4a1: +2 (0x4a3) the loose goop ("extra"), +6 (0x4a7) the stored goop, limited by the capacity at +0x145 (0x5e6; e.g. pickups at 0x87c22 add to +6 up to it). The panel's goop number is +2 plus +6 (level-2 save: 71 + 600 of 600 = 671). |
| 0x142f0 | code | panel gadget help text (eax = gadget, id at +0xc word) | wc | verified | Builds the hover tooltip text into the buffer at *data 0x14ca8 with sprintf (0x86b23), then 0x518b0 (eax = data 0x80bcc, edx = gadget, ebx = text) at 0x14509. Id 0xf the goop number ("Goop-O-Meter: (extra %d GOOP)", TheBase+2), 0x10 the goop meter (stored × 100 / capacity), 0x6, 0x7, 0x11, 0x1b others. Id 0x10's text is "100% of GOOP storage capacity". Port `goophelp.c` hooks 0x14509 and adds "(stored / capacity)" for id 0x10. |
| 0x518b0 | code | tooltip: set and draw (eax = help display data 0x80bcc, edx = gadget or thing, ebx = text) | wc | verified | 9 callers (gadget help 0x14509, things' names 0x577e1, 0x578d7, 0x6451b, 0x64bb6, ...). Measures the text (0x5ef70, font template 0x86b68), places it at gw_pointer_xy kept inside the screen width (0x9ca78), draws two boxes (0x86a10) and the text (0x5f120) at once. Port: wrapped in modern-mode levels (`zoom_tip`, zoom.c), drawn into the message layer at the window pointer's position there. |
| 0x86b4c | data | font state templates | 7 × 28 bytes (0x86b4c..0x86bf4) | verified | Text objects copy one into +0x36 when first used (e.g. 0x15c98), so an unused text object's font state is empty (0x5f120 then reads a null glyph table). Byte +4 of the font each points to: glyph height (7, 9, 0, 13, 6, 6, 8). |
| 0x86bbc / 0x86bf4 | data | font state templates 4 / 6 | 28 bytes | verified | 4: the lab's "80%" (+0x14 = 0x91, its colour base). 6: the top-of-map messages' font (data 0x5278 +0x36 is a copy; filled from the level start). |
| 0x5228 | data | the top-of-map message text buffer | text | verified | Starts with the font control codes 01 e4 02 ef (colour bases), the text after at +4 (0xd653). The message object 0x5278 keeps the type-out fade steps 01 eb 02 ed, 01 e9 02 ee, 01 e7 02 ef at +0x14. |
| 0x17465 | data | `gw_pointer_xy` | XY | verified | Pointer screen position, copied from lbDisplay.MMouseX/Y by the input code (0x4b1bb). |
| 0x84aa4 | data | `Engine` | GEngine (20 bytes) | verified | Layout as EngineRewrite `engine.hpp` (MAIN.MAP data.obj, high-confidence transfer): XStep, YStep, BaseX (0x84aac), BaseY (0x84ab0), AltScaler. ScrollHandler sets BaseX/Y = win. |
| 0x157e8 | data | `gw_currentIFC` | IFCBase* | verified | The interface in use (0x157ec plugIn = pending interface, 0x157f0 pullOut; GWRecomp 0x2EF7E8/EC). Set at 0x5838, 0x5d4f, 0x10c8b; compared with &0x85e9a (24 places). ScrollHandler ignores input while it equals &0x85e9a and 0x85e1d bit 0 is set. Meaning unknown (an interface pointer?). |
| 0x85e9a | data | `gw_ifcPls` | IFCPlanetside | verified | The level interface (GWRecomp 0x35FE9A); vptr at +7, slot 0 PlugIn (0x10c60), slot 1 PullOut. Other interfaces seen: 0x84ad8 main menu, 0x86034 options/load, 0x85ed4 end of level, 0x85ef8 (published by the loop top at 0x82800). |
| 0x5ab30 | code | `IFCOptions::Update()` | wc (eax = this) | verified | GWRecomp 0x6AB30. Hit test 0x98ed0 → id (also stored at 0x15816); with this+0x126 ≥ 0 (save name being edited) a different branch; else ids 0–9 through the jump table 0x5ab08 (id 9 = OK: pullOut = this, plugIn = this->[+9]); byte 0x84806 selects sub-modes 2/3. |
| 0x5ab41 | code | hit-test call in IFCOptions::Update | call 0x98ed0 | hooked | `vid_options_hit` (vga.c): returns 9 (OK) when nothing is hit and ESC is pressed (after ESC was up once on the screen), so ESC closes options. Also used by `GWPORT_LOAD`: selects the slot (this+4) and returns 4 (Load). |
| 0x5aca7 | code | IFCOptions::Update case 4 (Load) | — | verified | Needs this+0x19+slot ≠ 0; formats `save\save%d.sav` (slot this+4); calls 0x9fc90, 0xa2dd0, 0x14ad0, 0x95660, 0xa44d0, 0x5caf0(0x117a28); 0x11765c = 2, 0x117464 \|= 0x20; plugIn = &0x85e9a (level). |
| 0x5b070 | code | IFCOptions PlugIn slot scan | — | verified | Sets this+0x19+i (i 0..7) when save slot i exists. |
| 0x85f04 | data | the IFCOptions object | IFCOptions | verified | Its interface pointer is &0x86034 (= object + 0x130, the vtable member); Update's `this` is 0x85f04. +4 selected slot, +0x19..+0x20 slot used flags, +0x126 save name edit (< 0 none). |
| 0x71059 | code | main menu Options button | — | verified | 0x157ec = &0x86034, 0x157f0 = this + vtadj. |
| 0x92810 | code | main loop interface switch | — | verified | If 0x157ec ≠ 0: pullOut vt[1], plugIn vt[0] (vtable at object+7), 0x157e8 = plugIn, 0x157ec = 0. `GWPORT_LOAD` (vid_autoload_poll) requests options through 0x157ec/0x157f0. |
| 0x82824 | code | interface switch in the main loop | inline (`mov eax,[plugIn]` between PullOut and PlugIn) | hooked | Replaced by a call to `vid_interface_switch` (vga.c; all modes: resets the options ESC state). With GWPORT_WIDE it sets the screen to W×H for ifcPls and to 640×480 for every other interface, before its PlugIn. |
| 0x85e1d | data | `gw_unk_85e1d` | u8 | verified | See 0x157e8. Bit 0: the map does not scroll (GWRecomp: the scroll gate the scroller 0x69dd0 tests; also set while dragging a selection box). Port `hotkeys.c` WASD checks it. |
| 0x88a42 | data | `IFCBase_fullCopyToVRAM` | u8 | verified | IFCBase::fullCopyToVRAM (MAIN.MAP name). Set at 0x582f and 0x5a446. When set, RefreshFromBScreen (and 0xc9c0) clear the refresh_HR cells instead of counting them down. |
| 0x687b0 | code | MapDisplay::SetPanelRefreshZones | wc | guessed | v1.1 MapDisplay entries matched to MAIN.MAP by spacing (old + 0x56570, exact for this whole run): 0x687b0 SetPanelRefreshZones, 0x68810 CenterOn, 0x68960 GetDisplayCenter, 0x689a0 SelectAmbientSound, 0x68b30 PutThingInBucket, 0x69100 StaticSetZones, 0x69320 DrawMapSprites, 0x69510 DrawTopRow, 0x696f0 DrawBottomRow, 0x699e0 DrawLeftColumn, 0x69b80 DrawRightColumn, 0x69d00 ForceRedraw (verified: refreshColumns = 2 through the fill at 0x69d17, scroll = (leftEdge, 0), +0x33/+0x35 = view size from lbDisplay, scrollCount = 1, rebuilds the flat/iso maps; called by the port after a screen size change, as GWRecomp does), 0x69dd0 ScrollHandler, 0x6c230 DrawSingleColumn, 0x6c590 DrawRefreshColumns, 0x6c610 Draw. |
| 0x69dd0 | code | `MapDisplay::ScrollHandler()` → BBOOL | wc (eax = MapDisplay*) | rewritten | ER `bio/src/mapdisp.cpp`, hooked in `er_hooks.c`. Direction from lbKeyOn[0xC8/0xD0/0xCD/0xCB] or the pointer on a screen edge (x 0/639, y 0/479 hard-coded; now width/height − 1), ignored while 0x157e8 == &0x85e9a and 0x85e1d bit 0. Tables: tile steps 0x62c0, pixel steps 0x62e0 (8 directions, isometric). Moves win (wraps at 128), Engine.BaseX/Y = win, scroll += pixel step wrapped into [leftEdge, 640) × [0, 480) (now pitch × height), other = (640 − scroll.x, 480 − scroll.y), then the edge drawers through the jump table 0x69da4; scrollCount = 2; isoMap.topX/Y = (win − (0x26, 0x30)) & 127. Returns 0 (and counts scrollCount down) when not scrolling. Port: the step rate is `map_scroll_speed` (+ / −: 0.5, 0.67 or 1 step a turn) × `map_scroll_zoom` (zoom.c: 1 / zoom when zoomed in) × 1.25 straight up and down, through a counter: a turn without a step is handled like a turn without a scroll key, and up to two steps are taken in one turn. `map_scroll_rate` = canvas px per turn of that rate, for the port's glide. | The minimap corner (topX/topY) is v1.1's win − (0x26, 0x30) plus ER globals `map_radar_dx/dy`, set by the port (zoom.c `radar_follow`) to the whole tiles between the 640 × 480 view's centre and the zoomed view's centre.
| 0x69510 / 0x696f0 | code | `MapDisplay::DrawTopRow(n)` / `DrawBottomRow(n)` | wc (eax, dx = rows 16/32) | rewritten | ER `bio/src/mapdisp.cpp`. Draw the uncovered rows of every map column into b_screen: columns c0..other.x/32+c0 in the window before the horizontal wrap, then (scroll.x > leftEdge) the rest up to column 19 in a 640-wide window at scroll.x − 640; each split at the vertical wrap. 640/20 now pitch/pitch÷32. |
| 0x699e0 / 0x69b80 | code | `MapDisplay::DrawLeftColumn(n)` / `DrawRightColumn(n)` | wc (eax, dl = columns 1/2) | rewritten | ER `bio/src/mapdisp.cpp`. Draw the n leftmost (from c0) / rightmost (19 − c) map columns into b_screen and clear their refreshColumns entries; second pass for the rows after the vertical wrap. Left tests col×32 + scroll.x − leftEdge < GraphicsScreenWidth, right tests scroll.x − c×32 > leftEdge for the wrapped window. |
| 0x689a0 | code | `MapDisplay_SelectAmbientSound(md)` | wc | verified | Called by Draw on a full refresh. |
| 0x69100 | code | `MapDisplay_StaticSetZones(md)` | wc | verified | Called by Draw when there is no full refresh. |
| 0x69320 | code | `MapDisplay_DrawMapSprites(md)` | wc | verified | Called at the end of Draw. Sets the graphics window (0x86338) and sprite clip (0x5ee60) to x = leftEdge, w = GfxW − leftEdge, h = GfxH; sprite positions are relative to it. |
| 0x685c0 | code | MapDisplay: show side panel (leftEdge = 128) | wc (eax = MapDisplay*) | verified | Sets leftEdge = 0x80 and, through the pointer at data 0x858f8, the level's map gadget (data 0x65b8, id 5) to x = leftEdge (+0x2c), w = GfxW − leftEdge (+0x30). So the map gadget never covers x < leftEdge. |
| 0x1140a | code | call of the gadget hit test (0x98ed0) in the planetside update | wc (eax, dl) | patched | Result → data 0x15816 (gadget id, −1 = none). The hit test also sets the gadgets' hover/press state, which the order code uses. Wide mode: wrapped by `vid_level_hit` (vga.c), which first sets the map gadget to the whole screen width (x = 0, w = W), or to the original x = leftEdge, w = W − leftEdge while the pointer (data ptr 0x17668 → SWORD x, y; also data 0x17465/0x17467) is over the panel (x < leftEdge, y < 480). |
| 0x68b76 | code | PutThingInBucket: left cull `cmp $-40, ebx; jl` | inline | patched | View-relative x from 0x55630 below −40 is not bucketed. Wide mode (H > 480): call to `map_stub_cull` (hookthunk.S), limit `map_cull_left` = −(leftEdge + 40) while the strip is on. The view-relative x/y are also stored at md+0x11d1/0x11d3 for the md+0x37 thing. |
| 0x693b9 / 0x693e8 / 0x69252 / 0x69171 | code | thing Draw calls (vtable +0x24) in DrawMapSprites / StaticSetZones | inline | patched | Pass the view-relative x (bucket +2, or md+0x11d1). Wide mode (H > 480): stubs add `map_strip_dx` (= leftEdge while the strip is on, else 0). |
| 0x88fb0 / 0x89a20 / 0x804e0 | code | leaf sprite drawers (x, y, sprite[, colour table / colour]) | wc | patched | Relative to the graphics window. 0x863e0 / 0x865f0 (LbSpriteDraw-style, with flip flags 0x9cab8) end in 0x88fb0 / 0x89a20; 0x819c0 (walk-target flag) uses 0x804e0. Wide mode: wrapped (`mapsprites.c`); in the map view window (leftEdge, 0, W − leftEdge, H) each sprite is drawn again through a strip window (0, 480, leftEdge, H − 480). |
| 0x12e20 | code | planetside: draw the walk-target flag | wc | verified | Inlined IsOnScreen at 0x12e6d, then 0x819c0(x, y, sprite, colour). |
| 0xe1e0 | code | planetside click / band selection | wc (eax = IFCPls*) | verified | Called from 0xde60 (map gadget clicks, at 0x1144c). Makes the selection rectangle view relative (− leftEdge at 0xe250/0xe2a9) and tests things with the inlined IsOnScreen (0xe802, 0xe880). Modifiers (2026-12-10): Shift (lbKeyOn[0x2a]/[0x36]) skips things whose +0x78 is 3..6 (creature `cua`: pickup, collect, chop, build, i.e. creatures at work); Ctrl ([0x1d]/[0x9d]) without Alt selects nothing; Alt ([0x38]/[0xb8]) adds a pass over the 200-byte entries at data 0x622d6 (bit 0 of +0x70). Candidates: things 0x52f86..0x5c0d6 (0x7c each) of the player (+0x18 = data 0x17431) with +0x5e = 0x12 or 0xf, a true vtable+0x68 or +0x61 bit 0. |
| 0x47b0 | data | specRaceData[4] (speed, sight range, max ability, max strength; SLONG each) | 16 bytes a race | verified | Earthling 960/1792/100/70, Saurian 576/1280/75/100, Bohemian 1088/2048/75/65, Schnozzoid 832/1280/75/90. Port specinfo.c shows speed / 64 and the limits. |
| 0x2ec70 | code | PlSpec::MaxMoveSpeed | eax = PlSpec | verified | specRaceData[Specialist(+0xc0) race +0x15].speed. |
| 0x42c4 | data | ASpecies[] (creature species stats, GWRecomp creaturestat.hpp) | 45 bytes | verified | +0 smarts, +4 strength, +5 defense, +6 speed, +32 cost in goop. |
| 0x5d010 | code | call 0x5f120 in the specialist pad's drawer (0x5cf90) | call | hooked | Box text "name\nclass" (0xdfdb). Port specinfo.c: + "SPEED n", box height 0x15 -> 24 (0x5cfc5, 0x5d03c). |
| 0x577d9 / 0x578cf | code | sprintf of the crew portrait tooltips (0xdefc / 0xdf08) | call | hooked | Port specinfo.c (cdecl thunk): race, trait, max ability / strength. Shown by 0x518b0 at 0x577ec / 0x578e2 (hooked: 12 px a line). |
| 0x51961 | code | the tooltip's width (0x5ef70) in 0x518b0 | call | hooked | Port: the widest line of the text. Height `mov $0x18, eax` at 0x51917 (two lines) / `mov $0xc` at 0x5191e. Port padding (v0.9.21): heights 25 / 15, width + 8 (0x51966), text at + 4 (0x51a87, 0x51a81). |
| 0x6935c | code | sprite clip call (0x5ee60) in DrawMapSprites | wc | hooked | (leftEdge, 0, W - leftEdge, H). Port `map_strip_clip` (mapsprites.c): moved by map_strip_dx like the graphics window, as text (0x5f120) draws relative to it. |
| 0x33fb0 / 0x34064 | code | thing label text (centred 0x5f100) | call | verified | In a thing's draw after the sprite (0x81ae0 at x = di, y = [ebp-8]): own type-2 things a number (format 0xddb0); in a network game (0x17660 bit 0) other players' people their name (format 0xddb5, player +0x6e9) at y - 0x28. |
| 0x69121 / 0x69341 | code | graphics window call (0x86338) in StaticSetZones / DrawMapSprites | wc | patched | (leftEdge, 0, W − leftEdge, H). Wide mode (H > 480): `map_strip_window` moves the origin to x = 0 by `map_strip_dx`. The sprite clip (0x5ee60, used by text) is left as it was. |
| 0x6cd70 | data | mapDisplay | MapDisplay (4569 bytes) | verified | The game's only MapDisplay. All 18 PutThingInBucket callers load this address; Draw passes it to StaticSetZones and DrawMapSprites. The port checks it in the Draw hook (`map_sprites_check`). |
| 0x6cd88 | data | mapDisplay +0x18: the thing under the pointer | Thing * | verified | DrawMapSprites copies it from +0x37 (filled by PutThingInBucket). Port `input.c` (MD_HOVER), `queue.c` queue lines of the unit under the pointer. |
| md+0x3b (0x6cdab) | data | `MapDisplay::bucketThings[256]` (MapBucketThing, 10 bytes: +0 next index s16 (-1 none), +2 y, +4 yDev, +6 Thing*) | | relocated | Count `numBucketThings` (s16) at md+0x11bb, limit `cmp $0x100` at 0x68b55. Port `mapsprites.c` `map_pool_install`: the pool moves to `map_pool_mem` (8192 entries; at 0.5x a canvas holds more than 256 things). The base is replaced at 0x68bfc, 0x68c5c, 0x68ccc, 0x691a6 and 0x69373 by calls to `map_pool_a..e` (hookthunk.S). |
| 0x68810 | code | `MapDisplay::CentreOn(XY pos)` | wc (eax = MapDisplay*, edx = pos) | patched, hooked | Port `map_centre_on` (mapsprites.c) keeps the turn-0 call (the level start, before the level interface and its canvas) and repeats it once the canvas is set. Also called at 0x61bfd (the start, the current player's position). win = pos tile − (12 + h, 2 + h), h = ground height in tiles; (12, 2) = the middle of 640 × 480. Port `mapsprites.c` `centre_patch`: the imm8s at 0x6883d / 0x6884b follow the canvas size. 14 callers (number keys, radar, level update). |
| 0x68b30 | code | MapDisplay::PutThingInBucket(Thing*) → MapBucketThing* | wc (eax = MapDisplay*, edx = Thing*) | patched | Not rewritten (most of it is hover/selection logic: Thing virtuals +0x04/+0x20/+0x70, a jump table on thing type at 0x68b10, player table 0x17a3c). Skips things outside x −40..W−leftEdge+40 and y −10..H+40 (lbDisplay sizes already). Takes bucketThings[numBucketThings++] (max 256): x = sx, thing. Bucket = sy for 0 < sy < H (pushed at the head), else bucket 0 (yDev = sy) or 479 (yDev = sy − H), sorted by yDev. Port `mapsprites.c`: buckets moved, 479 → height − 1 (imm at 0x68c3d), re-patched to the canvas height − 1 when the zoom changes the canvas (`map_sprites_resize`): things below the screen are drawn at this bucket's row + sy − H. |
| 0x69100 / 0x69320 | code | StaticSetZones / DrawMapSprites bucket walk | inline | patched | Both walk the buckets from md+0xa3b to md+0x11bb (bucket index = screen row) and end with `0x5ee60(0, 0, 640, 480)`. Port `mapsprites.c`: walk over map_buckets[max(H, 480)], clip reset to W × H. |
| 0x68c7f 0x68cc8 0x68d19 0x68d4d 0x68d7f 0x6919b 0x6936b / 0x691af 0x6937e | code | md+0xa3b (buckets) / md+0xa3b end = md+0x11bb displacements | disp32 / imm32 | patched | Every code reference to MapDisplay::buckets in v1.1. The port points them at its own `map_buckets[2048]` (displacement = array − &mapDisplay), so screens taller than 480 do not run into numBucketThings. |
| 0x5f120 | code | font text renderer (eax = font state, edx = x, ebx = y, ecx = text) | wc | verified | Draws the game's own font (not LbTextDraw, which is unused in the level) into WScreen through the graphics window; justification flags at font state +0x10 (& 0x1c). Menus, the cheat line and the level messages use it. The temporarily logged callers are in NOTES. |
| 0x5f840 | code | font control code (eax = font state, edx = the text) | wc | verified | Bytes 1..0x1f in a text (jump table 0x5f7c0, byte − 1): 1 n sets +0x14 (the colour base the glyph shades are added to), 2 n sets +0x18, 3/4 and 5/6 set / clear flag bits 2 and 1 of +0x10, 7 / 8 / 0xb / 0xe justification (+0x10 & 0x1c), 0xa a new line. |
| 0xd6e0 | code | call 0x5f120 in the text object drawer 0xd440 | call | hooked | Draws text objects (eax = font state = object + 0x36; object +0 x, +4 y, +0x32 text). The message display's object at data 0x5278 draws the top-of-map messages ("LEVEL COMPLETE. PRESS RETURN", text.dat entry 564, and the engineer reports after it) at x = centre of the map area, y = 50; about 30 times a second, blinking. Port `zoom_msg_text` (zoom.c): in a modern-mode level that object draws into the message layer instead; other objects (help bubble, panel) draw as usual. |
| 0xd440 | code | text object draw (eax = object, edx = 0x62) | wc | verified | Typed-out text box; ends in the 0x5f120 call at 0xd6e0. Objects: 0x5278 message display, 0x58ac / 0x591c help bubble title / body, 0x5de8 / 0x5d78 panel creature info. |
| 0x86040 | data | the briefing (mission) screen object | struct | verified | Interface 0x86a11 = +0x9d1. +0x9a9 animation stage (0..3 set-up, 7 text typing, 9 = a click starts the level), +0x9b7 = going. Debug `start N`. |
| 0x7b11 | code | briefing: a click at stage >= 9 starts the level | inline in 0x79f0 | verified | +0x9b7 = 1, plugIn 0x157ec = 0x85eb0 (level loader), pullOut 0x157f0 = the briefing. Stage 7: the click finishes the text. |
| 0x85b89 | data | the landing pad panel (GWRecomp ClonePad: crew grid, team grid, launch) | struct | verified | Open (0x859bc points to it) on SELECT TEAM from level 4. Crew grid cell per class at (31, 204), (75, 206), (31, 240), (75, 242); red button (40, 357). Debug `team`. |
| player +0x15 | data | TheShip: numCrew, crew[32] (36 bytes: name[20], sex, race +21, class +22, ability +23, flags +32) | struct | verified | flags bit 0 = landed (0x658b3). |
| 0x15148 | data | help texts: title / text pointer pairs, 8 bytes a topic (topic - 1) | 8 bytes | verified | 83 topics (then the mission briefings): 1..33 buildings, 34..37 specialists, 38..42 creatures, 44..55 plants in species order, 56..83 panel, ideas, zones; 61 = HELP MODE. Debug `helpbox N` / `helpbox list`. Port specinfo.c appends the plant spread line to topics 44..55. |
| 0x4848 | data | PSpecies[12] (name[16], terrain[8], +0x18 seedTime, +0x19 range, +0x1a maxNeighbours, +0x1b lifeSpan) | 32 bytes a species | verified | Read by specinfo.c for the plant help. |
| 0x51af0 | code | show a help topic once (eax = seen flags 0x1aee2, dl = topic, bl = force) | wc | verified | Skipped while 0x17660 bit 0. Shows unless seen[topic] or help mode (0x859bb bit 2) / force; sets seen[topic], then 0x14900 on the bubble 0x80bfc with the pair at 0x15148. |
| 0x1162f | code | the "?" button: toggle help mode | inline | verified | Interface (0x858f4) +0xc7 bit 2 = help mode (0x859bb). On: a message (0x26c80) and topic 61 "HELP MODE" via 0x51af0 unless seen (0x1af1f). Debug `helpmode on|off`. |
| 0x80bfc | data | the help bubble | struct | verified | +0x48 = open (text being shown); drawn by 0x14c60. |
| 0x14c60 | code | help bubble draw (eax = bubble, data 0x80bfc) | wc | verified | Help mode, a click on a building or plant. Skips unless byte +0x48 is set. Centres the bubble sprite (*(0x85900)+0x5a) on the 640x480 screen (320, 240): black box 0x86a10, frame 0x863e0, text window 0x5ee60(x+15, y+16, ...), title and body text objects via 0xd440, then the picture copied straight into WScreen (+0x24e, 0x58 rows) when +0x208f bit 0. Called once at 0x134a0. |
| 0x134a0 | code | call 0x14c60 in the level draw | call | hooked | Port `zoom_help_draw` (zoom.c): in a modern-mode level, while the bubble is up, it draws into the message layer with WScreen offset so that the bubble sits 5 px right of the panel edge (x = 128), vertically centred. |
| 0xe000 | code | drag-select object draw (eax = object) | wc | verified | Called from the level draw at 0x12f92. Object fields: +0x25c start XY, +0x260 current XY (screen pixels), +0x267 flags (bit 1 pressed, bit 0 box active). Draws the box at 0xe097 with lbDisplay.DrawFlags |= 0x10 (outline), x relative to the map window (− leftEdge). Port: the call at 0x12f92 is hooked to remember the object (`zoom_drag_draw`); a zoom canvas switch moves both corners with the content (`zoom_after_present`). The start corner is set from the pointer (data 0x17465/0x17467) on the press (0xdf05), the current one on its moves (0xdec5). |
| 0xde60 | code | drag-select update | wc | verified | Starts on a press over the map gadget (id 5), becomes a box after 4 px; on release with bit 0 set selects through 0xe1e0. |
| 0xe097 | code | `LbDrawBoxCoords` call for the drag box (colour = byte 0x86a4d, on the stack) | call | hooked | Port `zoom_box_draw` (modern-mode level): records the box for the presenter (`lbScreenView.box`), drawn through the map crop under the GUI layer. |
| 0x86ad0 / 0x86a10 | code | `LbDrawBoxCoords(x1, y1, x2, y2, colour)` / `LbDrawBox` | wc + 1 stack arg, ret 4 | verified | MAIN.MAP names (high / medium). Writer of the box pixels: 0xa6309. |
| 0x86338 | code | set graphics window (x, y, w, h) | wc | verified | Sets lbDisplay.GraphicsWindowX/Y/Width/Height/Ptr from WScreen and GraphicsScreenWidth. |
| 0x6df4c | data | MessageDisplay object | | guessed | 0x252b0 / 0x252d0 are called on it (StartPlayerMessageTo / Update by the MAIN.MAP layout; the transferred Draw / KickOffLevelCompleteMessage addresses do not land on those functions in v1.1). |
| 0x5ee60 | code | set sprite clip window (x, y, w, h) | wc | verified | Clamps x/y to lbDisplay.GraphicsScreenWidth/Height and stores the window at 0x148e4/0x148e8/…. 36 callers. |
| 0x154e0 | code | MapDisplay::IsOnScreen(SWORD x, SWORD y) → BBOOL | wc (eax = MapDisplay*, dx = x, bx = y) | verified | 0 ≤ x < 640 − leftEdge and 0 ≤ y < 480 (x, y from mapxy_to_screenxy, view-relative). No callers: inlined everywhere, reading leftEdge as 0x6cd8d (= mapDisplay + 0x1d). |
| 0xe802 0xe880 0x12e6d 0x46ee5 0x54739 0x5ba3a 0x5c644 0x6bf1e 0x6c157 (+ 0x154ef) | code | inlined IsOnScreen: imm32 640, with 480 at 0xe825 0xe89b 0x12e88 0x46f00 0x54754 0x5ba55 0x5c65e 0x6bf32 0x6c16b (0x15507) | imm32 | patched | Map overlays skip things off this 640×480 view: the selection arrow over people, the range markers of ProjectLine (0x6bf1e) / ProjectCircle (0x6c157), others not identified yet. Port `mapsprites.c` patches both constants to the screen size. |
| 0x4d0 | code | Ethereal::DrawDeathRay(DeathRayType, 7 × long) | wc + stack | guessed | Name from MAIN.MAP (other build). Called only from Ethereal::DrawOnMap (0x11042, 0x1110e, 0x11132). Adds leftEdge to view-relative x for setup_vecs and the refresh marking (0x79f, 0x841). |
| 0x8e0 | code | Ethereal::DrawZoneBeam(6 × long) | wc + 3 stack, ret 0xc | verified | The ship's beam: lines (0x86a10, colour in 0x9cab8) through the graphics window, then six `trig` triangles (the light ring on the ground, colour 0x2e24 / mode 0x2e25) after setup_vecs(WScreen + leftEdge, 0, GFX_W, GFX_W − leftEdge, GFX_H) at 0xdbf, then refresh marking 0x64e40 with x + leftEdge (0xe79). Called only from DrawOnMap (0x111d4). |
| 0xea0 | code | Ethereal::DrawOnMap(short x, short y) | thing Draw (vtable, data 0x123e0) | verified | No direct callers: reached only from the sprite passes (DrawMapSprites / StaticSetZones), so in a wide strip pass its x includes map_strip_dx. |
| 0x79f 0x841 0xda6 0xe79 | code | `mov 0x6cd8d, %ax` (leftEdge) in DrawDeathRay / DrawZoneBeam | 6 bytes | patched | Port `mapsprites.c`: call `map_view_left_ax` (ax = leftEdge − map_strip_dx), so the triangles and refresh blocks are not shifted a second time in the wide strip pass. Unchanged in classic (map_strip_dx = 0). |
| 0x64e40 | code | mark refresh blocks (x, y, w, h, level) | wc (eax x, edx y, ebx w, ecx h) + 1 stack | verified | Screen rectangle → 32-px cells of the 20-wide refresh grid (0x9cbf8), clamped to GFX_W / GFX_H; stores the level byte where higher. |
| 0x54769 / 0x54770, 0x54813 / 0x5480e | code | overlay drawer clip window | imm32 640 / 480 | patched | After the IsOnScreen test at 0x54739: 0x5ee60(0, 0, 640 − leftEdge, 480) while drawing, then 0x5ee60(0, 0, 640, 480). Port: screen size. |
| 0x69d00 | code | `MapDisplay::ForceRedraw(md)` | wc | verified | Refresh columns all 2, scroll = (leftEdge, 0), other = (W − leftEdge, H), refresh level 1, overview maps, ambient sound. Does not move win: the port's zoom moves win before calling it. |
| md+0 (0x6cd70) | data | `MapDisplay::win` (XY, whole tiles, wraps at 128) | SWORD x, y | verified | The camera. win.x + 1 moves the view by (+32, +16) px, win.y + 1 by (−32, +16) (ScrollHandler's tables 0x62c0 / 0x62e0). Copied to Engine.BaseX/BaseY (data 0x84aac / 0x84ab0) and to isoMap topX/topY (md+0x30 / md+0x31 = (win − 0x26 / 0x30) & 0x7f). |
| 0x10210 | code | panel list draw (eax = list object = panel + 0x6b) | wc | verified | Called at 0x13059 (hooked, port `zoom_menu_draw`). A shown list goes to 0x107b0: graphics window 0x86338(55, 165, 300, 300) at 0x107c1 (hooked, `zoom_menu_clip`), then by mode obj[4] 0 / 1 / 2 to 0x10265 / 0x10471 / 0x1070b. Four rows 32 px apart from y = 216; top row (obj + obj[4])[6], count obj[0x4c]. |
| 0xfee9.. | code | panel list gadgets | inline | verified | Gadget 0x13: top − 1 while > 0; 0x14: top + 1 while top + 4 < count; 0x15: the row under the pointer ((y − 0xd8) / 32 + top). Port: the mouse wheel over the panel does the same (zoom.c `panel_wheel`). |
| 0x10265 / 0x10459 | code | panel building menu clip window | imm32 480 / 640 at 0x10266, 0x1026b, 0x1045a, 0x1045f | patched | 0x5ee60(55, 165, 640, 480) while drawing the engineer's building menu, then (0, 0, 640, 480). The reset cut the "LEVEL COMPLETE. PRESS RETURN" message at x = 640. Port: screen size. |
| 0x62056 | code | 0x5ee60(444, 0, 58, 480) | imm32 480 at 0x62057 | patched, untested | Screen not identified. Port: height = screen height. |
| 0x84e64 / 0x84e70 | code | 0x5ee60(0, 0, 640, 480) | imm32 at 0x84e65 / 0x84e71 | patched, untested | Not identified (looks like level setup). ecx survives the 0x9a908 call between. Port: screen size. |
| 0x753f0 / 0x754c7, 0x75f76 / 0x760bc | code | building drawer windows (thing type 0x3b) | wc calls to 0x86338 | patched | (leftEdge, 0, W − leftEdge, rows) clips a sinking (0x753f0) / rising (0x75f76) building, then (leftEdge, 0, W, H) restores. Absolute x = leftEdge, which shifted every later sprite in the wide-mode strip pass. Port: `map_strip_window_thing` during a strip pass. 0x753f0/0x754c7 (sinking) untested. |
| 0x75f57 / 0x75f5f | code | rising building clip height cap | imm32 479 at 0x75f59 / 0x75f60 | patched | Port (strip mode): screen height − 1. |
| 0x65b8 | data | planetside gadget table (MyGadget[], 40 bytes each) | MyGadget | verified | MAIN.MAP `ifcPls_gads[]` (the transferred v1.1 address 0xf148 is wrong: strings). First entry: flags 0x41a08, x 0, y 0, w 640, h 480, id 5, help 0x14830: the map. Then the panel's creature circles (x 19, y 177/217/258/299/339, ids 0–4). Port `mapsprites.c` sets the map gadget's w/h (data 0x65c0/0x65c2) to the screen size: map clicks, the building ghost and the walk-target flag need the pointer inside it. |
| 0x98ed0 | code | gadget under the pointer → id (stored at 0x15816 by the level update at 0x11300…) | wc | guessed | Generic gadget hit test (list at 0x9f4b4, pointer struct at *0x17668). |
| 0x13138 | code | text centred at (640 − w) / 2, y 240 | inline | guessed | Not patched yet (front end or message text?). |
| 0x6c230 | code | `MapDisplay::DrawSingleColumn(col, kind)` | wc (eax = MapDisplay*, dl = col, bl = MapRefreshColumn) | rewritten | ER `bio/src/mapdisp.cpp`, hooked in port `er_hooks.c` (GWPORT_NO_ER=1 runs the original). Draws one 32-px map column into b_screen (640-pitch torus): with scroll.y ≠ 0 first the part above the wrap (rows other.y..GraphicsScreenHeight into b_screen + scroll.x), then rows 0..other.y at b_screen + scroll.y×640 + scroll.x. Each part calls setup_vecs (window width 640 when col×32 + scroll.x ≥ GraphicsScreenWidth, else other.x + leftEdge) and draw_delta_column (kind = RC_FLAGS) or draw_column. flags bit 2 is set around the second part. Then marks refresh_HR rows ≥ 2: the ymin/32..ymax/32 rows (RC_FLAGS), else all 15. |
| 0x55f20 | code | `MapDisplay_draw_column(md, col, y0, y1)` | wc | verified | MapDisplay::draw_column: draws the terrain tiles of a column, rows y0..y1, through the polygon renderer into the setup_vecs window. |
| 0x565b0 | code | `MapDisplay_draw_delta_column(md, col, y0, y1, ymin, ymax)` | wc + 2 stack args (ymin*, ymax*), ret 8 | verified | MapDisplay::draw_delta_column: redraws only changed tiles and widens *ymin/*ymax to the pixel rows it drew (unchanged when nothing was drawn: 9999 / -9999). |
| 0x9cbf8 | data | refresh_HR (moved) | u8[15][20] | relocated | Dirty table of 32×32 screen blocks (drawsprr). Values ≥ 2 = copy from b_screen. About 40 users. The sprite drawers index it by screen position, so past 480 rows they wrote over 0x9cd24..0x9ce2x (lbScreenDirectAccessActive, the mouse remainders). The port repoints all 47 references (port `mapsprites.c` refresh_hr_relocate) at the 80×20 `refresh_HR` in ER `bio/src/mapdisp.cpp`; no link symbol here. |
| — | data | display object fields | | guessed | +0x08/+0x0a view x/y, +0x1d panel width (0 = no panel; the column loop starts at 4 = 128 px when set), +0x33/+0x35 view w/h, +0x11bd u8[20] column redraw flags, +0x11d5 refresh level, +0x11d6 counter. |
| 0x6c280–0x6c450 | code | in-game terrain tile blit setup | — | guessed | Per 32-px tile: compares col*32 + view_x with GraphicsScreenWidth. Background-buffer address = b_screen + y*640 + x (640 pitch hard-coded). Calls setup_vecs from 0x6c2cc / 0x6c38d / 0x6c43c. The display object has +0x08/+0x0a = view x/y and +0x33/+0x35 = view w/h. |
| 0x829e0 | code | game screen-mode setup (MAIN.MAP name unreliable) | wc | guessed | Mode 13 640x480 (or mode 1 320x200 when low-res), SetGraphicsWindow 640x480, LbMouseSetup, allocates b_screen. |

## Movement (SmartMovingThing; A* routes: EngineRewrite `bio/src/pathfind.cpp`)

Field offsets (EngineRewrite `smvthing.hpp`, checked against the code): Thing loc +0x07, tgt +0x0b, idx +0x0f, flags +0x15/+0x16, vtable +0x23; MovingThing altitude +0x27, velocity +0x2d, vector +0x39 (angle, pitch, speed); SmartMovingThing avoid +0x45, mflags +0x49 (u16), desiredAngle +0x4b, tgtBuilding +0x4d, moveTgt +0x50 (ThingIDX: s16 index, u8 type), impassableBits +0x53, routeTries +0x54. mflags: bits 0-1 avoiding (3 = waiting), 0x04 rescan, 0x08 rescan, 0x10 moving to the target, 0x20/0x200 done, 0x40/0x100 gave up. The map wraps: tile = (coord >> 8) & 0x7f, differences are taken in 15 bits (0x4ec60).

| Offset | Obj | Name | Signature | Status | Notes |
|---|---|---|---|---|---|
| 0x49f60 | code | `gw_SmartMovingThing_Physics(thing)` | wc | verified | SmartMovingThing::Physics, vtable +0x94 of creatures (0x11d04) and specialists (0x12060), which the port points at `pathfind_physics` (the original is still run). Every 32nd turn: out of an impassable spot (0x72dd0 / 0x156e0). (mflags & 3) == 3 (waiting): retest the target tile every 4th turn (vtable +0x8c), routeTries 20 → give up (mflags \|= 0x140). Moving (0x10): every 4th turn or on rescan picks where to go (avoid point, else tgt; a followed thing's place; an impassable tgt moved by 0x4ff20), line test 0x4f890 from loc (or the avoid point); blocked: ScanAroundObstacle (0x494c0). Then steering (vtable +0xb4), move (0x48330). Walkers arrive (0x4aa7e) at speed ≤ 0x100 within 32 units (0x4ec60 ≤ 0x400) and call vtable +0x98; flyers use SquareTrueRange (vtable +0xb8) ≤ 0x190. |
| 0x11d98 / 0x120f4 | data | Physics slot (+0x94) of the Creature / PlSpec vtables | code pointer | patched | Points at the port's `wct_pathfind_physics` (er_hooks.c `pathfind_install`; checked to hold 0x49f60 first). |
| 0x49b60 | code | SmartMovingThing::SquareTrueRangeToWhereGoingTo | wc | verified | Vtable +0xb8 (creatures override: 0x37700). Followed thing → range to it; flying → 3D range to tgt; avoiding (mflags & 3) → to the avoid point; else to tgt. |
| 0x49c10 | code | SmartMovingThing::VectorToWhereGoingTo(Vector &) | wc | verified | Vtable +0xbc (creatures: 0x37880). Same choice of point as 0x49b60. |
| 0x50260 | code | `gw_XY_IsPassable(xy, impassableBits, allowedBuilding, mover)` | wc → u8 | verified | eax = &XY. Building at the point (0x4f740) unless it is the allowed one; flying creatures (species move byte 3) pass; terrain (0x70d00) must not be in impassableBits; tile clutter (0x70910) < 10. |
| 0x4f890 | code | `gw_LineOfPassage(from, to, impassableBits, lastFree, mover, allowedBuilding)` | wc → u8 | verified | eax = &from, edx = to (XY), ecx = &lastFree; mover and building on the stack (ret 8). Steps 64 units along the line with the 0x50260 tests (inlined). 1 = clear (also when from itself is blocked), 0 = blocked and lastFree = the last free point. |
| 0x4ab40 | code | SmartMovingThing::SetMoveInDir(angle, distance, flag) | wc | verified | Up to 16 tries of a point at angle / distance (sine tables 0x87fc / 0x7ffc), each tested with 0x50190. Found: tgt = point, routeTries 20, moving; else gave up (mflags \|= 0x140). 13 callers. |
| 0x48150 | code | MovingThing thrust (vtable +0xa0) | wc | verified | Adds a thrust along the thing's angles to the velocity (+0x2d) and recomputes the vector (+0x39). |
| 0x3910 | code | SmartMovingThing::SetMoveToTgt(XY) | wc | verified | tgt = XY, +0x16 &= 0x3f, mflags \|= 0x14 and &= 0xeffc, routeTries 20, tgtBuilding and moveTgt cleared. Debug command `goto`. |
| 0x38e0 | code | SmartMovingThing::SetMoveToThing(Thing *) | wc | verified | As 0x3910, with moveTgt = the thing. |
| 0x3940 / 0x3950 / 0x3960 | code | SetRescanPath / ClearAvoidLooping / ClearAvoidActive | wc | verified | mflags \|= 4 / +0x16 &= 0x7f / mflags &= 0xeffc and +0x16 &= 0x7f. |
| 0x47920 | code | ThingIDX → Thing * | wc | verified | By type: creature 0x52f86 × 124, plant 0x5c0d6 × 51, specialist 0x622d6 × 200, building 0x63276 × 67, effect 0x67576 × 81, event 0x6b4be × 61, drone 0x6bade × 97, ethereal 0x6c6fe. |
| 0x4ec60 | code | wrapped squared distance (XY *, XY) | wc | verified | Differences in 15 bits (shl 1, sar 1). |
| 0x17472 | data | `gw_game_turn` | u32 | verified | The game turn counter (also in Game state). |
| 0x472c | data | `gw_species_move` | 2 bytes per species | verified | Byte 0 == 3: the species flies (0x50260, 0x4f890). |
| 0x52f86 | data | `gw_creatures` | Creature[300], 124 bytes | verified | Vtable 0x11d04. |
| 0x622d6 | data | `gw_plspecs` | PlSpec[20], 200 bytes | verified | Vtable 0x12060. |
| 0x63276 | data | `gw_buildings` | Building[256], 67 bytes | verified | |

## Network (Bullfrog dos_net library; the port's driver: `port/src/net.c`)

The "IPX" service talks to an external real-mode driver through a shared command block, not to IPX itself. The port is that driver, over TCP. symbols_v11.csv's addresses for these library functions are wrong; the ones below are from the code.

| Offset | Obj | Name | Type | Status | Notes |
|---|---|---|---|---|---|
| 0x8418e | code | command line `-i:N` | inline | verified | Lowercase only, the number from 2 characters after the letter (atoi 0x9b0f6). Calls LbNetworkSetupIPXAddress(N); 0 gives "NETWORK INITIALIZATION ERROR" (data 0xe420) and exit. Sets runFlags 0x17660 bit 2 (network mode). `-n` is not an option (usage, exit). |
| 0xabb0 | data | library timeout | dword | verified | clock() centiseconds (0x94dda → 0xac1aa, from the DOS time of day). SessionCreate sets 3000, SessionJoin 5000. On timeout get_players_packets (0xadf8c) calls 0xaee04 for the missing players, broadcasts 2 s and returns -1. The port keeps it at 0x7fffffff while playing. |
| 0x82b90 | code | turn exchange | wc, returns al | verified | Called from 0x83010; LbNetworkExchange 0x9b5dc → ipx exchange 0xadcac. Hooked: injects PA_QUIT for the players given up on. |
| 0x179c0 | data | turn records | 4 × 13 bytes | verified | +0x0a action byte, +0x0b checksum. |
| 0x83136 | code | process_packets | | verified | Action jump table at 0x82f7c (0..0x22; handlers in v1.0 player.cpp order: 3 pPA_MOVE_TO 0x66570, 4 ABORT_MOVE 0x669f0, 5 IFC_GO 0x66630, 7 ADD_TEAM_MEMBER 0x668b0, 8 REMOVE_TEAM_MEMBER 0x66910, 9 SET_DROP_ZONE 0x66920, 0xa LANDING 0x66940, 0xc CREATE_A_CREATURE 0x66a50, 0xe RANDOM_SEED 0x66a40, 0xf CHEAT 0x66c00, 0x10 IFC_MOVE_GO 0x66750, 0x11 SET_SENTINEL_ZONE 0x671d0, 0x12 GROUP 0x67090, 0x13 UPGRADE_BUILDING 0x675e0, 0x14 ACTIVATE_BUILDING 0x67600, 0x15 IFC_ABORT_SPECIAL 0x66700, 0x17 SET_SHEPHERD_THING 0x672a0 (the port's creature order), 0x18 SET_SHIELD_MODE 0x676c0, 0x19 CREATURE_ACTION 0x677a0; names from the size order, hints): 1 PA_QUIT (0x832ec, sets player +0x6e3), 11 0x8339e, 31 pause toggle 0x833dc. A checksum mismatch sets runFlags 0x17660 bit 0x80 → resync at 0x835a2. |
| 0x82d10 | code | resync | | verified | Draws "RESYNCING" (text 621; text pointer table 0x14cac, this one 0x15660), calls 0x4be20(0x17a28, player). |
| 0x4e130 | code | network game-over check | wc (eax = game 0x17a28) | verified | Called at 0x838d5 when 0x17660 bit 1. One player left: 0x9b638(me) (→ 0xaee04 ipx stop), 0x17464 bit 0x40, interface → 0x85ed4 (win) or 0x85ef8. |
| 0xaee04 | code | ipx player stop | wc (eax = player) | verified | For the own player as host with players left: sends for 500 cs (callback *0x9f680), then clears the session (+0x0a, 0xa24bf, 0xa25a1, the list). |
| 0x14890 | code | level-won banner setup | wc (eax = interface 0x858f4) | verified | Text 564 (pointer 0x1557c) into interface +0x595 +0x10; also 0x110e3. Not called on the network win. |
| 0x5ef70 | code | text width | wc (eax font, edx string) | verified | Hooked: NULL string = width 0 (the network win's banner). |
| 0x639e0 | code | IFCCustom (Multiplay) Draw | wc (eax = this, data 0x84ae4) | verified | vtable data 0x12010 (PlugIn 0x62960, PullOut 0x62c30, Draw, Update 0x62db0). Modem branch draws the baud (0x4d28 table, +0x3fd) at (205, 180), COM +0x3fe at (317, 146), the phone +0x3ff clipped at 0x640ff. Hooked: the address field on NETWORK. |
| 0x62d40 | code | IFCCustom::Update id jump table | 27 dwords (absolute) | verified | id - 0xa; 0x63912 = the end of the dispatch. Port: id 0x20 (baud) → a stub that flags the port box click. |
| 0x150cc | data | text pointer 280 "QUIT" (Multiplay, NETWORK) | dword | verified | The network branch's labels: 0x150d8 NETWORK, 0x150c4 NEW, 0x150c8 JOIN, 0x150cc QUIT (at 430, 180). Port: LOCAL / INTERNET while the screen draws. |
| 0x70d0 | data | IFCCustom hotspot: phone field | 0x28 bytes | verified | Hotspots 0x6f90..0x70f8 (byte 0 flags, bit 0 = off; x +4, y +6, id +0x0c): name 0x1d, connection 0x1f, baud 0x20, phone 0x23, COM 0x24. Update dispatches id - 0xa through code 0x62d40; id 0x23 → 0x637c2: text edit 0x5530(0x84800, +0x3ff, 32). |
| 0x5320 | code | text edit key (eax = 0x84800) | wc | verified | Appends the typed character (0x9cbf0 key) at the end, Backspace (0x9cafe) removes the last, Enter → +6 = 2, Esc → +6 = 3 and the old text (+8) back. |
| 0x5530 | code | text edit start | wc + 1 stack arg | verified | eax = edit state 0x84800 (+0 buffer, +6 0x84806 = editing), edx = buffer, ebx = max length. |
| 0x62240 | code | end of level PlugIn (0x85ed4) | wc | verified | vtable 0x11fa0: loads data\\winscr.pal (file list 0x60cc via 0x5090; pointer 0x85ed6; the lose PlugIn 0x62530 losescr.pal, 0x6124 / 0x85efa) but leaves setting it to the film (port: movie.c sets it); PlugIn 0x62240 (winscr.dat, biowin film 0x829d0, campaign + 1 at 0x623a1), PullOut 0x623d0, draw 0x62500, update 0x62460 (a click, 0x1746d bit 1 → next briefing or main menu 0x84ad8). |
| 0x9bc94 | code | `LbNetworkSetupIPXAddress(addr)` | wc | verified | Clears the service record 0x9f654 (12 bytes) and stores addr at 0xa2490. |
| 0xa2490 | data | the driver block pointer | u8* | verified | Linear address of the driver's command block. +0 interrupt, +2 function, +4 length, +8 socket, +0x0a session active (2 = playing), +0x0b list count, +0x0c/+0x0d player numbers, +0x0e/+0x12 destination network/node, +0x2a/+0x2e own network/node (the driver's), +0x46+i slot i full, +0x64 send buffer, +0x64 + i*0x21c receive slot i, +0x280 address list (14 bytes each). Functions: 1 poll, 2/4 send to one, 3 broadcast, 5/0x0b send to the list, 8 open socket, 9 close. Called by DPMI 0300h (helpers 0xabb1b, 0xabb43) with the interrupt from +0. |
| 0x9f654 | data | `NetworkServicePtr` (TbNetworkService copy) | 12 bytes | verified | +6 (0x9f65a) the type: 1 IPX (the block), 2..5 serial / modem on COM1..4 (record +0x10a8 the port), 6 another driver (0xafea0..). The LbNetwork* functions switch on it. |
| 0x9b4d8 | code | `LbNetworkServiceStart(service)` | wc | verified | IPX: socket = 0x4545 + service flags (+0x0a), at most 0x4fff, byte-swapped; driver function 8 (0xada6c). |
| 0x9b6a8 | code | `LbNetworkReset` (service stop) | wc | verified | IPX: driver function 9 with the socket at +8 (0xadae8), then 40 polls; the type goes back to 0. |
| 0xacb20 | code | the driver call (`CallIPX(fn)`) | wc | verified | Writes fn at +2 and calls the interrupt with empty registers. Most callers inline the same sequence. |
| 0xacc44 | code | `ipx_create_session(name, ..)` | wc | verified | Polls 300 ms for a session of the same name (the slots, game id 0xa2496 at packet +2, name at +4), then sets up the header 0xa2494 ("BU", game id, name, node +0x1c, network +0x22, type +0x2a) and the player list 0xa24c1 (8 x 0x1c: network, node, name +0x0a, used +0x1a); count 0xa25a1, own number 0xa24bf. |
| 0xacee8 | code | `ipx_join_session` | wc | verified | Packets of type 2 (function 2) to the host until it answers. |
| 0xad470 | code | `ipx_session_list` | wc | verified | Collects type-1 packets (the host's session announcements, 0x10f bytes) from the slots. |
| 0xad680 | code | `ipx_update` | wc | verified | The host broadcasts its session (function 3, 0x10f bytes) every 100 ms while the session is open. |
| 0xad990 | code | send to one address | wc | verified | eax data, edx length, ebx node, ecx network; function 2. |
| 0xae3ac / 0xae544 | code | send to every other player | wc | verified | Header + data, the list at +0x280 (skips the own number); functions 5 / 0x0b (0x0b adds a per-player value from 0xa29d8). |
| 0x62b18 / 0x64550 | code | network-mode tests (runFlags bit 2) | inline | verified | The only users of the bit: the Multiplay screen's default connection (0 network) and SetService. |
| 0x64540 | code | `IFCCustom::SetService(this, kind)` | wc | verified | IFCCustom (0x858e9) +0x3f9 kind: 0 network (only in network mode, else 1), 1 serial, 2 modem; service type +0x429 = 1 or COM port (+0x3fe) + 1. |
| 0x63798 | code | the connection button's step (`jge` after `cmp $2`) | inline | patched | Steps 0 → 1 → 2 → 0. Port `net.c` makes it a `jmp`: always 0, NETWORK (modem and serial off). |

## Strings / misc data

| Offset | Obj | Name | Notes |
|---|---|---|---|
| 0x174b1 / 0x17531 | data | CD path / HD path strings | |
| 0xd624 | data | `"ERROR memory %s (F=…)"` | Format string for GW.ERR. |
