/* The official 1.1 patch, applied by the launcher without running it.
 *
 * Bullfrog's patch (gwpatch1.exe, unpacking to Gwp.exe + PATCH.EXE + readme
 * files) is a DOS program. Gwp.exe is a PKLITE self-extractor with an
 * ordinary ZIP archive (deflate) of complete v1.1 files under patch/:
 *   GW.EXE, modem.cfg            -> GAME\GW.EXE, GAME\MODEM.CFG
 *   data/ (CUSTOM.PAL, ...)      -> GAME\DATA\
 *   lscr/CUSTOM??.DAT            -> GAME\DATA\   (6 languages)
 *   levels/ (CUST013.DAT, ...)   -> GAME\LEVELS\
 *   text/<lang>/TEXT.DAT         -> GAME\DATA\TEXT.DAT (one language)
 * PATCH.EXE only picks the language and runs Gwp.exe with paths. This file
 * does the same with its own ZIP reader: the user picks the patch (Gwp.exe,
 * gwpatch1.exe or a .zip holding one of them, found one level down), every
 * entry is inflated and its CRC checked, the new GW.EXE must be v1.1
 * (size + CRC32, gwv11.h), and only then are the replaced files copied to
 * GAME\_prepatch_backup\ and the new ones written. GWPort carries no data
 * of the patch.
 *
 * game_clear_readonly() clears the read-only flag of every file under the
 * game folder: files copied from the CD keep it, and the original
 * PATCH.EXE (and the game's saves) fail on them. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gwv11.h"
#include "patch11.h"

void gw_log(const char *fmt, ...);

/* ---- CRC-32 --------------------------------------------------------------- */

static uint32_t crc32(const uint8_t *p, size_t n)
{
    static uint32_t t[256];
    if (!t[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
    uint32_t c = 0xFFFFFFFFu;
    while (n--) c = t[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

/* ---- inflate (RFC 1951) ----------------------------------------------------- */

typedef struct {
    const uint8_t *in;
    size_t in_n, pos;
    uint32_t bits;
    int nbits;
    uint8_t *out;
    size_t out_n, opos;
    int err;
} Inf;

static int getbits(Inf *s, int n)
{
    uint32_t v = s->bits;
    while (s->nbits < n) {
        if (s->pos >= s->in_n) { s->err = 1; return 0; }
        v |= (uint32_t)s->in[s->pos++] << s->nbits;
        s->nbits += 8;
    }
    s->bits = v >> n;
    s->nbits -= n;
    return (int)(v & ((1u << n) - 1));
}

typedef struct { short count[16], symbol[320]; } Huff;

static int build(Huff *h, const short *len, int n)
{
    short offs[16];
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    if (h->count[0] == n) return 0;
    int left = 1;
    for (int l = 1; l < 16; l++) {
        left <<= 1;
        left -= h->count[l];
        if (left < 0) return -1;
    }
    offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = offs[l] + h->count[l];
    for (int i = 0; i < n; i++)
        if (len[i]) h->symbol[offs[len[i]]++] = (short)i;
    return left;
}

static int decode(Inf *s, const Huff *h)
{
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= getbits(s, 1);
        if (s->err) return -1;
        int c = h->count[l];
        if (code - c < first) return h->symbol[index + (code - first)];
        index += c;
        first += c;
        first <<= 1;
        code <<= 1;
    }
    s->err = 1;
    return -1;
}

static const short LBASE[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const short LEXT[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                               3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const short DBASE[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385,
                                513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const short DEXT[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                               7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

static int codes(Inf *s, const Huff *lc, const Huff *dc)
{
    for (;;) {
        int sym = decode(s, lc);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (s->opos >= s->out_n) return -1;
            s->out[s->opos++] = (uint8_t)sym;
        } else if (sym == 256) return 0;
        else {
            sym -= 257;
            if (sym >= 29) return -1;
            int len = LBASE[sym] + getbits(s, LEXT[sym]);
            int ds = decode(s, dc);
            if (ds < 0 || ds >= 30) return -1;
            size_t dist = (size_t)DBASE[ds] + getbits(s, DEXT[ds]);
            if (s->err || dist > s->opos || s->opos + len > s->out_n) return -1;
            for (; len; len--, s->opos++) s->out[s->opos] = s->out[s->opos - dist];
        }
    }
}

static int inflate_buf(const uint8_t *in, size_t in_n, uint8_t *out, size_t out_n)
{
    Inf s = {in, in_n, 0, 0, 0, out, out_n, 0, 0};
    Huff lc, dc;
    short len[320];
    int last;
    do {
        last = getbits(&s, 1);
        int type = getbits(&s, 2);
        if (s.err) return -1;
        if (type == 0) {   /* stored */
            s.bits = 0;
            s.nbits = 0;
            if (s.pos + 4 > s.in_n) return -1;
            unsigned n = s.in[s.pos] | s.in[s.pos + 1] << 8;
            s.pos += 4;
            if (s.pos + n > s.in_n || s.opos + n > s.out_n) return -1;
            memcpy(s.out + s.opos, s.in + s.pos, n);
            s.pos += n;
            s.opos += n;
        } else if (type == 1) {   /* fixed codes */
            int i = 0;
            for (; i < 144; i++) len[i] = 8;
            for (; i < 256; i++) len[i] = 9;
            for (; i < 280; i++) len[i] = 7;
            for (; i < 288; i++) len[i] = 8;
            build(&lc, len, 288);
            for (i = 0; i < 30; i++) len[i] = 5;
            build(&dc, len, 30);
            if (codes(&s, &lc, &dc)) return -1;
        } else if (type == 2) {   /* dynamic codes */
            static const short ord[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            int nlen = getbits(&s, 5) + 257, ndist = getbits(&s, 5) + 1, ncode = getbits(&s, 4) + 4;
            if (nlen > 286 || ndist > 30) return -1;
            int i = 0;
            for (; i < ncode; i++) len[ord[i]] = (short)getbits(&s, 3);
            for (; i < 19; i++) len[ord[i]] = 0;
            if (s.err || build(&lc, len, 19) != 0) return -1;
            for (i = 0; i < nlen + ndist;) {
                int sym = decode(&s, &lc);
                if (sym < 0) return -1;
                if (sym < 16) len[i++] = (short)sym;
                else {
                    int l = 0, rep;
                    if (sym == 16) {
                        if (!i) return -1;
                        l = len[i - 1];
                        rep = 3 + getbits(&s, 2);
                    } else if (sym == 17) rep = 3 + getbits(&s, 3);
                    else rep = 11 + getbits(&s, 7);
                    if (i + rep > nlen + ndist) return -1;
                    while (rep--) len[i++] = (short)l;
                }
            }
            if (s.err || !len[256]) return -1;
            int e = build(&lc, len, nlen);
            if (e < 0 || (e > 0 && nlen - lc.count[0] != 1)) return -1;
            e = build(&dc, len + nlen, ndist);
            if (e < 0 || (e > 0 && ndist - dc.count[0] != 1)) return -1;
            if (codes(&s, &lc, &dc)) return -1;
        } else return -1;
    } while (!last);
    return s.opos == out_n ? 0 : -1;
}

/* ---- ZIP entries -------------------------------------------------------------- */

#define R16(p) ((uint32_t)(p)[0] | (uint32_t)(p)[1] << 8)
#define R32(p) (R16(p) | R16((p) + 2) << 16)

typedef struct {
    char name[96];
    uint8_t *data;
    uint32_t size;
} Entry;

typedef struct {
    Entry e[48];
    int n;
} Patch;

/* The sizes and CRC of local header h: from the header, or (bit 3: written
 * after the data) from the central directory record of the same name. */
static int entry_sizes(const uint8_t *b, size_t n, size_t h, uint32_t *crc, uint32_t *csz, uint32_t *usz)
{
    const uint8_t *p = b + h;
    *crc = R32(p + 14);
    *csz = R32(p + 18);
    *usz = R32(p + 22);
    if (!(R16(p + 6) & 8)) return 0;
    uint32_t nl = R16(p + 26);
    for (size_t i = 0; i + 46 <= n; i++) {
        const uint8_t *c = b + i;
        if (c[0] != 'P' || c[1] != 'K' || c[2] != 1 || c[3] != 2) continue;
        if (R16(c + 28) != nl || i + 46 + nl > n || memcmp(c + 46, p + 30, nl)) continue;
        *crc = R32(c + 16);
        *csz = R32(c + 20);
        *usz = R32(c + 24);
        return 0;
    }
    return -1;
}

/* Every entry of the ZIP data in b (after any self-extractor stub) whose
 * name passes want(), inflated and CRC checked. Returns entries found, or -1
 * on a damaged entry. The data of the other entries is skipped, not
 * searched: an archive deflated again (Gwp.exe in a zip) shows the inner
 * headers nearly raw, cut every 64 KB by the stored blocks' headers. */
static int zip_walk(const uint8_t *b, size_t n, int (*want)(const char *), Entry *out, int max)
{
    int got = 0;
    for (size_t i = 0; i + 30 <= n; i++) {
        const uint8_t *p = b + i;
        if (p[0] != 'P' || p[1] != 'K' || p[2] != 3 || p[3] != 4) continue;
        uint32_t method = R16(p + 8), nl = R16(p + 26), xl = R16(p + 28);
        if ((method != 0 && method != 8) || !nl || nl >= sizeof out->name || i + 30 + nl + xl > n) continue;
        char name[96];
        memcpy(name, p + 30, nl);
        name[nl] = 0;
        int text = 1;
        for (uint32_t k = 0; k < nl; k++) text &= name[k] >= 0x20 && name[k] < 0x7f;
        if (!text) continue;   /* bytes of the self-extractor's stub, not a header */
        uint32_t crc, csz, usz;
        size_t d = i + 30 + nl + xl;
        int sized = !entry_sizes(b, n, i, &crc, &csz, &usz) && d + csz <= n;
        if (!want(name)) {
            if (sized) i = d + csz - 1;
            continue;
        }
        if (!sized || usz > 64u << 20) goto fail;
        uint8_t *u = malloc(usz ? usz : 1);
        if (!u) goto fail;
        int bad = method == 0 ? (csz != usz || (memcpy(u, b + d, usz), 0)) : inflate_buf(b + d, csz, u, usz);
        if (bad || crc32(u, usz) != crc) {
            gw_log("patch: entry %s is damaged", name);
            free(u);
            goto fail;
        }
        if (got == max) { free(u); goto fail; }
        snprintf(out[got].name, sizeof out[got].name, "%s", name);
        out[got].data = u;
        out[got].size = usz;
        got++;
        i = d + csz - 1;
    }
    return got;
fail:
    while (got) free(out[--got].data);
    return -1;
}

static int want_patch(const char *name) { return !_strnicmp(name, "patch/", 6); }

static int want_inner(const char *name)   /* Gwp.exe, gwpatch1.exe, a zip */
{
    size_t l = strlen(name);
    return l > 4 && (!_stricmp(name + l - 4, ".exe") || !_stricmp(name + l - 4, ".zip"));
}

static void free_patch(Patch *pt)
{
    for (int i = 0; i < pt->n; i++) free(pt->e[i].data);
    pt->n = 0;
}

/* the patch/ entries in b, or in an .exe / .zip inside it (two levels down):
 * 0, -1 not found, -2 damaged */
static int find_patch(const uint8_t *b, size_t n, Patch *pt, int depth)
{
    int k = zip_walk(b, n, want_patch, pt->e, 48);
    if (k > 0) { pt->n = k; return 0; }
    if (k < 0) return -2;
    if (depth >= 2) return -1;
    Entry in[8];
    int m = zip_walk(b, n, want_inner, in, 8);
    if (m < 0) return -2;
    int r = -1;
    for (int i = 0; i < m && r != 0; i++) {
        int q = find_patch(in[i].data, in[i].size, pt, depth + 1);
        if (q == 0 || r == -1) r = q;
    }
    for (int i = 0; i < m; i++) free(in[i].data);
    return r;
}

/* ---- the game folder ----------------------------------------------------------- */

static int mkdirs(const char *path)   /* the folders of a file path */
{
    char p[MAX_PATH * 2];
    snprintf(p, sizeof p, "%s", path);
    for (char *q = p + 3; *q; q++)
        if (*q == '\\') {
            *q = 0;
            if (!CreateDirectoryA(p, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return -1;
            *q = '\\';
        }
    return 0;
}

static int write_file(const char *path, const uint8_t *d, uint32_t n)
{
    DWORD a = GetFileAttributesA(path);
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesA(path, a & ~FILE_ATTRIBUTE_READONLY);
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    DWORD w = 0;
    BOOL ok = WriteFile(h, d, n, &w, NULL) && w == n;
    CloseHandle(h);
    return ok ? 0 : -1;
}

static void clear_ro(const char *dir, int *count)
{
    char p[MAX_PATH * 2];
    snprintf(p, sizeof p, "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(p, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        snprintf(p, sizeof p, "%s\\%s", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) clear_ro(p, count);
        else if (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) {
            if (SetFileAttributesA(p, fd.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY)) (*count)++;
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

int game_clear_readonly(const char *dir)
{
    char g[MAX_PATH * 2];
    snprintf(g, sizeof g, "%s\\GW.EXE", dir);
    if (!dir[0] || GetFileAttributesA(g) == INVALID_FILE_ATTRIBUTES) return 0;   /* not a game folder */
    int count = 0;
    clear_ro(dir, &count);
    if (count) gw_log("game folder: cleared the read-only flag of %d files", count);
    return count;
}

/* where patch/<rel> goes, or NULL to leave it out (another language's text) */
static const char *target(const char *rel, const char *lang, char *buf, size_t n)
{
    const char *f = strrchr(rel, '/') ? strrchr(rel, '/') + 1 : rel;
    char up[64];
    snprintf(up, sizeof up, "%s", f);
    CharUpperA(up);
    if (!_stricmp(rel, "GW.EXE") || !_stricmp(rel, "modem.cfg")) snprintf(buf, n, "%s", up);
    else if (!_strnicmp(rel, "data/", 5) || !_strnicmp(rel, "lscr/", 5)) snprintf(buf, n, "DATA\\%s", up);
    else if (!_strnicmp(rel, "levels/", 7)) snprintf(buf, n, "LEVELS\\%s", up);
    else if (!_strnicmp(rel, "text/", 5)) {
        if (_strnicmp(rel + 5, lang, 2) || rel[7] != '/' || _stricmp(f, "TEXT.DAT")) return NULL;
        snprintf(buf, n, "DATA\\TEXT.DAT");
    } else return NULL;
    return buf;
}

int patch11_apply(const char *dir, const wchar_t *patch_file, char *msg, size_t msg_n)
{
    char g[MAX_PATH * 2];
    snprintf(g, sizeof g, "%s\\GW.EXE", dir);
    DWORD ga = GetFileAttributesA(g);
    snprintf(g, sizeof g, "%s\\DATA", dir);
    DWORD da = GetFileAttributesA(g);
    if (!dir[0] || ga == INVALID_FILE_ATTRIBUTES || da == INVALID_FILE_ATTRIBUTES || !(da & FILE_ATTRIBUTE_DIRECTORY)) {
        snprintf(msg, msg_n, "Choose your Gene Wars GAME folder first");
        return -1;
    }
    HANDLE h = CreateFileW(patch_file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { snprintf(msg, msg_n, "Could not open the patch file"); return -1; }
    DWORD sz = GetFileSize(h, NULL), got = 0;
    uint8_t *b = sz != INVALID_FILE_SIZE && sz < (64u << 20) ? malloc(sz) : NULL;
    BOOL rd = b && ReadFile(h, b, sz, &got, NULL) && got == sz;
    CloseHandle(h);
    if (!rd) { free(b); snprintf(msg, msg_n, "Could not read the patch file"); return -1; }

    static Patch pt;
    int r = find_patch(b, sz, &pt, 0);
    free(b);
    if (r) {
        snprintf(msg, msg_n, r == -2 ? "The patch file is damaged: download it again"
                                     : "That file is not the official Gene Wars 1.1 patch");
        return -1;
    }

    int ret = -1, exe = -1;
    for (int i = 0; i < pt.n; i++)
        if (!_stricmp(pt.e[i].name, "patch/GW.EXE")) exe = i;
    if (exe < 0 || pt.e[exe].size != GW_V11_SIZE || crc32(pt.e[exe].data, pt.e[exe].size) != GW_V11_CRC32) {
        snprintf(msg, msg_n, "That patch does not hold the Gene Wars v1.1 GW.EXE");
        goto out;
    }
    game_clear_readonly(dir);
    /* the port starts the game in English (CONFIG.INI): its TEXT.DAT */
    const char *lang = "en";
    int done = 0;
    for (int i = 0; i < pt.n; i++) {
        char rel[MAX_PATH], dst[MAX_PATH * 2], bak[MAX_PATH * 2];
        if (!target(pt.e[i].name + 6, lang, rel, sizeof rel)) {
            if (pt.e[i].name[strlen(pt.e[i].name) - 1] != '/') gw_log("patch: %s left out", pt.e[i].name);
            continue;
        }
        snprintf(dst, sizeof dst, "%s\\%s", dir, rel);
        snprintf(bak, sizeof bak, "%s\\_prepatch_backup\\%s", dir, rel);
        if (GetFileAttributesA(dst) != INVALID_FILE_ATTRIBUTES && GetFileAttributesA(bak) == INVALID_FILE_ATTRIBUTES &&
            (mkdirs(bak) || !CopyFileA(dst, bak, TRUE))) {
            snprintf(msg, msg_n, "Could not back up %s", rel);
            goto out;
        }
        if (mkdirs(dst) || write_file(dst, pt.e[i].data, pt.e[i].size)) {
            snprintf(msg, msg_n, "Could not write %s", rel);
            goto out;
        }
        gw_log("patch: %s -> %s (%u bytes)", pt.e[i].name, rel, pt.e[i].size);
        done++;
    }
    snprintf(msg, msg_n, "Patched to 1.1: %d files (the old ones are in _prepatch_backup)", done);
    gw_log("patch: %s", msg);
    ret = 0;
out:
    free_patch(&pt);
    return ret;
}
