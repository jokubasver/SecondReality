/*
 * RAYSCRL - a sword scrolls through the reflections of a raytraced water
 * scene (WATER/DEMO.PAS, ROUTINES.ASM).
 *
 * Three precalculated maps say where each pixel of the 158x34 scroll
 * buffer shows on the screen.  The sword moves a pixel every 3 VGA frames.
 * Amiga version: 32 colours, 16 for the background, 16 for the sword.  Only
 * the scroll buffer pixels whose colour changes with a step are drawn, right
 * on the visible screen as in the original.  Each pixel has code, made at
 * the start, that flips its screen pixels in a bitplane, byte by byte;
 * up to 8000 screen pixels change in a step, so nothing else is fast enough.
 */
#include "kernel.h"
#include "water_data.h"

#define PL 8000
#define LINE0 0x48

struct row { u16 *edge, *end; const u16 *tab; u8 *code; };
void water_step(const struct row *r, u8 *mid);
extern const u16 water_handlers[64];

static u32 cop[64] CHIPDATA;
static u16 *colp;
static struct row rows[35];
static u16 *edges, *tab;
static u8 *code;
static int made;                    /* rows with code */

/* appends the flip of the bits m in the word at o from register a(r) */
static inline u16 *flip(u16 *c, int r, u16 m, u16 o)
{
    static const s8 bit[256] = {
        [1] = 1, [2] = 2, [4] = 3, [8] = 4, [16] = 5, [32] = 6, [64] = 7, [128] = 8 };
    if ((u8)m && m > 255) {
        *c++ = 0x0a68 | r;                      /* eori.w #m,o(ar) */
        *c++ = m;
    } else {
        int b;
        if ((u8)m) o++;
        else m >>= 8;
        b = bit[m];
        if (b)
            *c++ = 0xb128 | (b - 1) << 9 | r;   /* eor.b d(b - 1),o(ar) */
        else {
            *c++ = 0x0a28 | r;                  /* eori.b #m,o(ar) */
            *c++ = m;
        }
    }
    *c++ = o;
    return c;
}

/* makes the code of the next row; returns 0 if there is none left */
static int make_row(void)
{
    static const u16 *off = woff, *mask = wmask, *edge = wedge;
    static const u8 *count = wcount;
    static u16 *c, *t, *e;
    struct row *r = rows + made;
    u16 *base;
    int x, k, n;
    if (made == 34) return 0;
    if (!made) {
        c = (u16 *)code;
        t = tab;
        e = edges;
    }
    base = c;
    r->code = (u8 *)base;
    r->tab = t;
    r->edge = r->end = e;
    for (n = wedges[made]; n > 0; n--) {
        *e++ = *edge++ << 2;
        *e++ = water_handlers[*edge++];
    }
    *e++ = 0x7fff;                              /* beyond the strip */
    e++;
    for (x = 0; x < SCR; x++) {
        int m = *count++;
        const u16 *o = off;
        const u16 *b = mask;
        *t++ = (u8 *)c - (u8 *)base;
        for (n = m; n > 0; n--)
            c = flip(c, 1, *b++, *o++);
        *c++ = 0x4ed2;                          /* jmp (a2) */
        *t++ = (u8 *)c - (u8 *)base;
        for (n = m; n > 0; n--) {
            u16 a = *off++, w = *mask++;
            const u16 *g = (const u16 *)(bg + a);
            s16 d = a - 5 * PL / 2;
            for (k = 0; k < 5; k++, g += PL / 2, d += PL) {
                u16 f = *g & w;
                if (f) c = flip(c, 6, f, d);
            }
        }
        *c++ = 0x4ed2;
    }
    made++;
    if (made == 34) k_flush_cache();
    return 1;
}

/* the sword moves on to scroll position p */
static void step(int p)
{
    struct row *r;
    const u8 *w = wcols;
    int d = p << 2;
    for (r = rows; r < rows + 34; r++) {
        int a = d + (*w++ << 2), b = d + (*w++ << 2);
        while (*r->edge < a) r->edge += 2;
        while (*r->end <= b) r->end += 2;
        r->tab -= 2;
    }
    water_step(rows, bg + 5 * PL / 2);
}

/* level 0..64 of the final palette */
static void set_pal(int l)
{
    int i;
    u16 *d = colp + 1;
    const u8 *c = wpal;
    for (i = 0; i < 32; i++, c += 3, d += 2)
        *d = (mulu16(c[0], l) >> 8) << 8 | (mulu16(c[1], l) >> 8) << 4 | mulu16(c[2], l) >> 8;
}

void part_main(void)
{
    u32 *c = cop, t0;
    int i, co, f, fp, fadeout = -1, p = 0;
    code = k_alloc_fast(WCODE);
    tab = k_alloc_fast(34 * SCR * 4);
    edges = k_alloc_fast(sizeof(wedge) + 34 * 4);
    *c++ = CMOVE(R_DIWSTRT, 0x2c81);
    *c++ = CMOVE(R_DIWSTOP, 0x2cc1);
    *c++ = CMOVE(R_DDFSTRT, 0x0038);
    *c++ = CMOVE(R_DDFSTOP, 0x00d0);
    *c++ = CMOVE(R_BPL1MOD, 0);
    *c++ = CMOVE(R_BPL2MOD, 0);
    *c++ = CMOVE(R_BPLCON1, 0);
    *c++ = CMOVE(R_BPLCON2, 0);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    colp = (u16 *)c;
    for (i = 0; i < 32; i++)
        *c++ = CMOVE(R_COLOR00 + i * 2, 0);
    for (i = 0; i < 5; i++) {
        u32 a = (u32)bg + i * PL;
        *c++ = CMOVE(R_BPL1PTH + i * 4, a >> 16);
        *c++ = CMOVE(R_BPL1PTH + i * 4 + 2, a & 0xffff);
    }
    *c++ = CWAIT(LINE0, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x5200);
    *c++ = CWAIT_PAL;
    *c++ = CWAIT((LINE0 + 200) & 0xff, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *c++ = CEND;
    set_pal(0);
    k_set_copper(cop);
    /* (the code is made while waiting) */
    while (!k_exit() && k_mus_plus() < 0 && !k_mus_after(88, 0))
        if (!make_row()) k_waitvbl();
    co = k_mus_order;
    /* fade in (one step every 2 VGA frames) */
    t0 = k_frames;
    while (!k_exit() && (f = (k_frames - t0) * 7 / 5) < 128) {
        set_pal(f / 2);
        if (!make_row()) k_waitvbl();
    }
    set_pal(64);
    /* wait for the next pattern, row 16 */
    while (!k_exit() && (k_mus_order == co || k_mus_row < 16))
        if (!make_row()) k_waitvbl();
    while (make_row()) ;
    t0 = k_frames;
    while (!k_exit()) {
        f = (k_frames - t0) * 7 / 5;
        if (fadeout < 0 && k_mus_plus() == -11) fadeout = f;
        if (fadeout >= 0) {
            fp = f - fadeout + 1;
            if (fp >= 64) break;
            set_pal(64 - fp);
        }
        /* a pixel every 3 VGA frames.  Where the screen is full a step can
         * take a little longer; the sword then catches up afterwards */
        if (p < f / 3 + 1 && p < STEPS) {
            step(++p);
#ifdef WATERLAG
            k_stat(f / 3 + 1 - p + 100);
        } else {
            u32 t = k_frames;
            while (t == k_frames) ;
        }
#else
        } else
            k_waitvbl();
#endif
    }
    set_pal(0);
    k_waitvbl();
}
