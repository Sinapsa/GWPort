/* The area GW.EXE is loaded into. It is part of this executable's BSS, and
 * gwport.exe is linked at a fixed base without ASLR, so every address in the
 * game is a link-time constant: the generated linker script (from
 * docs/gw_v11_symbols.md, see tools/gen_gwlink.py) defines the game's
 * variables and functions as gw_image + offset, which is how the EngineRewrite
 * code links straight to the game's own data. */
#include <stdint.h>

#include "gwv11.h"

uint8_t gw_image[GW_IMAGE_SIZE] __attribute__((aligned(4096)));
