/* Addresses inside GW.EXE v1.1 (build "Nov 26 1996", 1251658 bytes).
 * Offsets are relative to the LE object they live in:
 *   object 1 = code (_TEXT), object 3 = data (DGROUP).
 * Data names are Watcom runtime variables (cstrt386), matched against
 * MAIN.MAP (Aug 9 build) with a constant delta of 0xa08. */
#ifndef GW_V11_H
#define GW_V11_H

#define GW_V11_SIZE   1251658u
#define GW_V11_CRC32  0x79539f5fu

/* object 1: code */
#define GW_CODE_cstart        0x9f96c  /* LE entry point, replaced by our startup */
#define GW_CODE_InitRtns      0xb871c  /* __InitRtns(eax = max priority) */
#define GW_CODE_CMain         0xb86cd  /* __CMain(): builds argv, calls main, exits */

/* object 3: Watcom runtime variables set by cstrt386 */
#define GW_DATA_dynend        0xb75c
#define GW_DATA_curbrk        0xb760
#define GW_DATA_LpCmdLine     0xb764
#define GW_DATA_LpPgmName     0xb768
#define GW_DATA_psp           0xb76c   /* uint16 selector */
#define GW_DATA_STACKLOW      0xb770
#define GW_DATA_STACKTOP      0xb774
#define GW_DATA_no87          0xb78c   /* uint16 */
#define GW_DATA_Extender      0xb78e   /* uint8: 1 = Rational DOS/4G */
/* code object: DGROUP selector that interrupt handlers reload into DS (__GETDS) */
#define GW_CODE_saved_ds      0x9fc41  /* uint16, set by _cstart_ */
#define GW_DATA_ExtenderSub   0xb78f   /* uint8 */
#define GW_DATA_Envptr        0xb791   /* char* */
#define GW_DATA_Envseg        0xb795   /* uint16 */
#define GW_DATA_osmajor       0xb797   /* uint8 */
#define GW_DATA_osminor       0xb798   /* uint8 */
#define GW_DATA_scratch_ptr   0x14ca8  /* void* "*SCRATCH" buffer (0x2000 bytes) */
#define GW_DATA_bss_start     0x12860
#define GW_DATA_bss_end       0xa6c50

/* Layout of the loaded image (gw_image in gwimage.c): offsets of the LE
 * objects from its start, from their link addresses (object 1 at 0x10000).
 * tools/gen_gwlink.py uses the same values for the linker symbols. */
#define GW_IMAGE_SIZE   0x1B0000
#define GW_OBJ1_OFFSET  0x000000   /* code */
#define GW_OBJ2_OFFSET  0x0E0000
#define GW_OBJ3_OFFSET  0x0F0000   /* data (DGROUP) */
#define GW_OBJ4_OFFSET  0x1A0000

#endif
