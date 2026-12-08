#include "le.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }

int le_load(const char *path, LeImage *img, char *err, size_t errlen)
{
    memset(img, 0, sizeof(*img));
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, errlen, "cannot open %s", path);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(size);
    if (!b || fread(b, 1, size, f) != (size_t)size) {
        fclose(f);
        free(b);
        snprintf(err, errlen, "cannot read %s", path);
        return -1;
    }
    fclose(f);

    int rc = -1;
    uint32_t h = rd32(b + 0x3C);
    if (h + 0xC4 > (uint32_t)size || b[h] != 'L' || b[h + 1] != 'E') {
        snprintf(err, errlen, "%s is not a DOS/4GW LE executable", path);
        goto out;
    }
    const uint8_t *H = b + h;
    uint32_t num_pages = rd32(H + 0x14);
    img->eip_obj = rd32(H + 0x18);
    img->eip = rd32(H + 0x1C);
    uint32_t page_size = rd32(H + 0x28);
    uint32_t last_page = rd32(H + 0x2C);
    uint32_t objtab = rd32(H + 0x40), nobj = rd32(H + 0x44);
    uint32_t pagemap = rd32(H + 0x48);
    uint32_t fixpage = rd32(H + 0x68), fixrec = rd32(H + 0x6C);
    uint32_t data_pages = rd32(H + 0x80);
    if (nobj == 0 || nobj > LE_MAX_OBJECTS) {
        snprintf(err, errlen, "unexpected object count %u", nobj);
        goto out;
    }

    /* One block, objects laid out at their original relative distances
     * (keeps addresses comparable with the original link while debugging). */
    uint32_t lo = 0xFFFFFFFF, hi = 0;
    uint32_t pmi[LE_MAX_OBJECTS], pmc[LE_MAX_OBJECTS];
    img->num_objects = nobj;
    for (uint32_t i = 0; i < nobj; i++) {
        const uint8_t *e = H + objtab + i * 24;
        LeObject *o = &img->obj[i];
        o->vsize = rd32(e);
        o->pref_base = rd32(e + 4);
        o->flags = rd32(e + 8);
        pmi[i] = rd32(e + 12);
        pmc[i] = rd32(e + 16);
        if (o->pref_base < lo) lo = o->pref_base;
        uint32_t end = o->pref_base + ((o->vsize + 0xFFF) & ~0xFFFu);
        if (end > hi) hi = end;
    }
    img->block_size = hi - lo;
    /* Prefer the original addresses so MAIN.MAP-style addresses match in a debugger. */
    img->block = VirtualAlloc((void *)(uintptr_t)lo, img->block_size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!img->block)
        img->block = VirtualAlloc(NULL, img->block_size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!img->block) {
        snprintf(err, errlen, "VirtualAlloc of %u bytes failed", (unsigned)img->block_size);
        goto out;
    }
    for (uint32_t i = 0; i < nobj; i++)
        img->obj[i].mem = img->block + (img->obj[i].pref_base - lo);

    /* page data */
    uint32_t page_owner_obj[4096], page_owner_off[4096];
    if (num_pages >= 4096) {
        snprintf(err, errlen, "too many pages");
        goto out;
    }
    memset(page_owner_obj, 0, sizeof(page_owner_obj));
    for (uint32_t i = 0; i < nobj; i++) {
        LeObject *o = &img->obj[i];
        for (uint32_t p = 0; p < pmc[i]; p++) {
            uint32_t lp = pmi[i] + p;
            const uint8_t *pe = H + pagemap + (lp - 1) * 4;
            uint32_t num = (pe[0] << 16) | (pe[1] << 8) | pe[2];
            uint32_t foff = data_pages + (num - 1) * page_size;
            uint32_t psz = (num == num_pages) ? last_page : page_size;
            uint32_t dst = p * page_size;
            uint32_t n = psz;
            if (dst + n > o->vsize) n = o->vsize > dst ? o->vsize - dst : 0;
            if (foff + n > (uint32_t)size) {
                snprintf(err, errlen, "page %u outside file", lp);
                goto out;
            }
            memcpy(o->mem + dst, b + foff, n);
            page_owner_obj[lp] = i + 1;
            page_owner_off[lp] = dst;
        }
    }

    /* fixups */
    for (uint32_t lp = 1; lp <= num_pages; lp++) {
        uint32_t start = rd32(H + fixpage + (lp - 1) * 4);
        uint32_t end = rd32(H + fixpage + lp * 4);
        if (!page_owner_obj[lp])
            continue;
        LeObject *so = &img->obj[page_owner_obj[lp] - 1];
        const uint8_t *p = H + fixrec + start, *stop = H + fixrec + end;
        while (p < stop) {
            uint8_t src = p[0], flg = p[1];
            p += 2;
            int count = 1;
            int16_t single = 0;
            if (src & 0x20) {
                count = *p++;
            } else {
                single = (int16_t)rd16(p);
                p += 2;
            }
            if (flg & 0x03) {
                snprintf(err, errlen, "unsupported import fixup");
                goto out;
            }
            uint32_t tobj;
            if (flg & 0x40) { tobj = rd16(p); p += 2; }
            else tobj = *p++;
            uint32_t toff;
            if ((src & 0x0F) == 0x02) toff = 0;
            else if (flg & 0x10) { toff = rd32(p); p += 4; }
            else { toff = rd16(p); p += 2; }
            if ((src & 0x0F) != 0x07 || tobj < 1 || tobj > nobj) {
                snprintf(err, errlen, "unsupported fixup type %#x -> obj %u", src, tobj);
                goto out;
            }
            uint32_t target = (uint32_t)(uintptr_t)img->obj[tobj - 1].mem + toff;
            for (int k = 0; k < count; k++) {
                int16_t so_off = (src & 0x20) ? (int16_t)rd16(p + 2 * k) : single;
                int32_t at = (int32_t)page_owner_off[lp] + so_off;
                /* fixups straddling a page are listed in both pages: write is idempotent */
                if (at < 0 || (uint32_t)at + 4 > so->vsize)
                    continue;
                memcpy(so->mem + at, &target, 4);
                img->num_fixups++;
            }
            if (src & 0x20)
                p += 2 * count;
        }
    }
    rc = 0;
out:
    free(b);
    if (rc && img->block) {
        VirtualFree(img->block, 0, MEM_RELEASE);
        img->block = NULL;
    }
    return rc;
}
