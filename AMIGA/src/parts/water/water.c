/*
 * RAYSCRL - a sword scrolls through the reflections of a raytraced water
 * scene (WATER/DEMO.PAS, ROUTINES.ASM).
 *
 * Three precalculated maps say where each pixel of the 158x34 scroll
 * buffer shows on the screen; one map is redrawn per frame.  Amiga
 * version: the background in 16 colours, the sword as plane 5 that tints
 * it (colours 16-31), and only the pixels whose sword bit changed since
 * that map was last drawn are written.
 */
#include "kernel.h"
#include "water_data.h"

#define PL 8000
#define LINE0 0x48

struct run { const u16 *map; const u8 *now, *old; u16 n; };
void ray_draw(const struct run *r, u8 *screen);

static u8 *scr[2];                  /* double buffered */
static u32 *cop[2];
static u16 *colp[2];
static u8 full[96];

/* draws the maps with the sword at scroll position p into a buffer that
 * shows it at position q <= p: only the columns it covers in either */
static void draw(u8 *screen, int p, int q)
{
    static const u16 *const maps[3] = { wmap1, wmap2, wmap3 };
    static const u16 *const index[3] = { wix1, wix2, wix3 };
    static struct run runs[3 * 34 + 1];
    struct run *r = runs;
    const u8 *row = swmask;
    int y, m;
    for (y = 0; y < 34; y++, row += FW) {
        int a = swext[y * 2] - p, b = swext[y * 2 + 1] - q;
        if (a < 0) a = 0;
        if (b > 157) b = 157;
        if (a > b) continue;
        a = (y * 21 + (a >> 3)) * 2;
        b = (y * 21 + (b >> 3) + 1) * 2;
        for (m = 0; m < 3; m++) {
            const u16 *ix = index[m];
            int n = ix[b + 1] - ix[a + 1];
            if (!n) continue;
            r->map = maps[m] + ix[a];
            r->now = row + p;
            r->old = row + q;
            r->n = n;
            r++;
        }
    }
    r->n = 0;
    ray_draw(runs, screen);
}

/* level 0..64 of the final palette */
static void set_pal(int l)
{
    int i;
    for (i = 0; i < 32; i++) {
        const u8 *c = full + i * 3;
        u16 v = (((c[0] * l >> 6) >> 2) << 8) | (((c[1] * l >> 6) >> 2) << 4) | ((c[2] * l >> 6) >> 2);
        colp[0][i * 2 + 1] = v;
        colp[1][i * 2 + 1] = v;
    }
}

void part_main(void)
{
    int last[2] = { 0, 0 };
    u32 *c, t0;
    int i, b, co, f, fp = 0, fadeout = -1, scp = 0;
    /* background colours 0-15, the sword's own colours 16-31 */
    for (i = 0; i < 48; i++) {
        full[i] = bgpal[i];
        full[48 + i] = swpal[i];
    }
    for (b = 0; b < 2; b++) {
        scr[b] = k_alloc(PL * 5);
        memcpy(scr[b], bg, PL * 4);
        cop[b] = k_alloc(64 * 4);
        c = cop[b];
        *c++ = CMOVE(R_DIWSTRT, 0x2c81);
        *c++ = CMOVE(R_DIWSTOP, 0x2cc1);
        *c++ = CMOVE(R_DDFSTRT, 0x0038);
        *c++ = CMOVE(R_DDFSTOP, 0x00d0);
        *c++ = CMOVE(R_BPL1MOD, 0);
        *c++ = CMOVE(R_BPL2MOD, 0);
        *c++ = CMOVE(R_BPLCON1, 0);
        *c++ = CMOVE(R_BPLCON2, 0);
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        colp[b] = (u16 *)c;
        for (i = 0; i < 32; i++)
            *c++ = CMOVE(R_COLOR00 + i * 2, 0);
        for (i = 0; i < 5; i++) {
            u32 a = (u32)scr[b] + i * PL;
            *c++ = CMOVE(R_BPL1PTH + i * 4, a >> 16);
            *c++ = CMOVE(R_BPL1PTH + i * 4 + 2, a & 0xffff);
        }
        *c++ = CWAIT(LINE0, 0x07);
        *c++ = CMOVE(R_BPLCON0, 0x5200);
        *c++ = CWAIT_PAL;
        *c++ = CWAIT((LINE0 + 200) & 0xff, 0x07);
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        *c++ = CEND;
    }
    set_pal(0);
    k_set_copper(cop[0]);
    while (!k_exit() && k_mus_plus() < 0 && !k_mus_after(88, 0))
        k_waitvbl();
    co = k_mus_order;
    /* fade in (one step every 2 VGA frames) */
    t0 = k_frames;
    while (!k_exit() && (f = (k_frames - t0) * 7 / 5) < 128) {
        set_pal(f / 2);
        k_waitvbl();
    }
    set_pal(64);
    /* wait for the next pattern, row 16 */
    while (!k_exit() && (k_mus_order == co || k_mus_row < 16))
        k_waitvbl();
    /* scroll: the sword moves a pixel every 3 VGA frames */
    t0 = k_frames;
    b = 1;
    for (;;) {
        f = (k_frames - t0) * 7 / 5;
        if (k_exit()) break;
        if (fadeout < 0 && k_mus_plus() == -11) fadeout = f;
        if (fadeout >= 0) {
            fp = (f - fadeout) + 1;
            if (fp >= 64) break;
            set_pal(64 - fp);
        }
        /* the three maps cover different screen pixels: all three are
         * drawn at the same scroll position into the hidden buffer, then
         * it is shown (drawn one per frame at moving positions they
         * interleave into stripes) */
        scp = f / 3 + 1;
        if (scp > FW - 158) scp = FW - 158;
        draw(scr[b], scp, last[b]);
        last[b] = scp;
        k_set_copper(cop[b]);
        b ^= 1;
        k_waitvbl();
    }
    set_pal(0);
    k_waitvbl();
}
