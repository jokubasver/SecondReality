/*
 * Outlines for blitter fills: lines with one dot per row, drawn by the
 * blitter into interleaved planes of 320 pixels (vecasm.S), and cutting them
 * to the screen.
 */
#ifndef VALINE_H
#define VALINE_H
#include "kernel.h"

struct va_pt { u32 pos, speed; };       /* x << 23 | y << 8 */
struct va_edge { s16 a, b, planes; };   /* points as byte offsets */
struct va_scr { u16 row[256]; u32 column[320]; };
void va_draw(const struct va_edge *e, int n, const struct va_pt *p, u8 *planes, const struct va_scr *t);

/* planes of more than 32 KB: row 0 is at -first */
static void va_screen(struct va_scr *t, int stride, int first)
{
    int i;
    for (i = 0; i < 256; i++)
        t->row[i] = mulu16(i, stride) - first;
    for (i = 0; i < 320; i++)
        t->column[i] = (u32)((i & 15) << 12 | 0x0b4a) << 16 | (i >> 4) * 2;
}

/* the blitter's registers that stay the same for all lines */
static void va_setup(int stride)
{
    k_wait_blitter();
    BLTAFWM = 0xffff;
    BLTALWM = 0xffff;
    BLTADAT = 0x8000;
    BLTBDAT = 0xffff;
    BLTCMOD = stride;
    BLTDMOD = stride;
    BLTAPT = 0;
}

static inline s16 va_div(s32 a, s16 b)
{
    __asm__("divs.w %1,%0" : "+d"(a) : "d"(b) : "cc");
    return a;
}

/* lines cut to the screen, with points of their own */
static struct va_pt *va_cpt;            /* the next free point ... */
static s16 va_coff;                     /* ... its offset */
static struct va_edge *va_ce;           /* the next free edge */

static void va_segment(int x0, int y0, int x1, int y1, int planes)
{
    if (y0 >= y1) return;
    va_cpt[0].pos = (u32)x0 << 23 | (u32)y0 << 8;
    va_cpt[1].pos = (u32)x1 << 23 | (u32)y1 << 8;
    va_ce->a = va_coff;
    va_ce->b = va_coff + 8;
    va_ce->planes = planes;
    va_ce++;
    va_cpt += 2;
    va_coff += 16;
}

/* A line, cut to 320 x h pixels.  What is right of the screen goes along the
 * border, so every row keeps its dot: the fill starts there (on the left it
 * ends with the row anyway).  Up to two segments. */
static void va_clip(int x0, int y0, int x1, int y1, int planes, int h)
{
    s16 dx, dy;
    int xa, xb, ya, yb, y;
    if (y0 > y1) {
        y = y0; y0 = y1; y1 = y;
        y = x0; x0 = x1; x1 = y;
    }
    if (y1 <= 0 || y0 >= h || y0 == y1) return;
    dx = x1 - x0;
    dy = y1 - y0;
    xa = x0; xb = x1; ya = y0; yb = y1;
    if (y0 < 0) {
        xa = x0 + va_div(muls16(-y0, dx), dy);
        ya = 0;
    }
    if (y1 > h) {
        xb = x0 + va_div(muls16(h - y0, dx), dy);
        yb = h;
    }
#define VA_CUT(x) (y0 + va_div(muls16((x) - x0, dy), dx))
#define VA_LIMIT(y) if (y > yb) y = yb; if (y < ya) y = ya
    if (dx < 0) {
        if (xa > 319) {
            y = xb > 319 ? yb : VA_CUT(319);
            VA_LIMIT(y);
            va_segment(319, ya, 319, y, planes);
            xa = 319;
            ya = y;
        }
        if (xb < 0) {
            y = xa < 0 ? ya : VA_CUT(0);
            VA_LIMIT(y);
            xb = 0;
            yb = y;
        }
    } else {
        if (xa < 0) {
            y = xb < 0 ? yb : VA_CUT(0);
            VA_LIMIT(y);
            xa = 0;
            ya = y;
        }
        if (xb > 319) {
            y = xa > 319 ? ya : VA_CUT(319);
            VA_LIMIT(y);
            va_segment(319, y, 319, yb, planes);
            xb = 319;
            yb = y;
        }
    }
    va_segment(xa, ya, xb, yb, planes);
}

#endif
