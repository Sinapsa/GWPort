/* Loader for DOS/4GW "LE" executables: maps the player's own GW.EXE into
 * this process and applies its relocations so the code can run natively. */
#ifndef GW_LE_H
#define GW_LE_H

#include <stdint.h>
#include <stddef.h>

#define LE_MAX_OBJECTS 8

typedef struct {
    uint32_t vsize;
    uint32_t pref_base;   /* base address in the original link */
    uint32_t flags;
    uint8_t *mem;         /* where it lives in this process */
} LeObject;

typedef struct {
    int num_objects;
    LeObject obj[LE_MAX_OBJECTS];
    int eip_obj;
    uint32_t eip;
    uint8_t *block;       /* the area holding all objects */
    size_t block_size;
    unsigned num_fixups;
} LeImage;

/* Loads and relocates into target (zeroed, page-aligned, executable).
 * Returns 0 on success; on failure writes a message to err. */
int le_load(const char *path, LeImage *img, uint8_t *target, size_t target_size, char *err, size_t errlen);

/* Address of offset `off` in 1-based object `obj` */
static inline void *le_ptr(const LeImage *img, int obj, uint32_t off)
{
    return img->obj[obj - 1].mem + off;
}

#endif
