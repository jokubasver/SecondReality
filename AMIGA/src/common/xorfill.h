/* Edge toggling + blitter area fill (for XOR filled / glenz vectors). */
#ifndef XORFILL_H
#define XORFILL_H
#include "kernel.h"

/* xfedge.S */
void xf_rows(u8 *p0, u8 *p1, u8 *p2, u32 x, u32 step, int off, int n, int mode);

/* Toggles one pixel per row along the edge in np (1..3) planes of 320
 * pixels, rows [ytop, ybottom) within [0, cy1); x is clamped to the plane. */
static void xf_edge(u8 *const *plane, int np, int xa, int ya, int xb, int yb, int cy1)
{
    s32 step, x;
    int dy;
    if (ya == yb)
        return;
    if (ya > yb) {
        int t = xa; xa = xb; xb = t;
        t = ya; ya = yb; yb = t;
    }
    if (yb <= 0 || ya >= cy1)
        return;
    dy = yb - ya;
    {
        s32 qr = xb - xa;
        s16 q, r;
        u32 f;
        __asm__("divs.w %1,%0" : "+d"(qr) : "d"((s16)dy) : "cc");
        q = qr;
        r = qr >> 16;
        if (r < 0) { q--; r += dy; }
        f = (u32)(u16)r << 16;
        __asm__("divu.w %1,%0" : "+d"(f) : "d"((s16)dy) : "cc");
        step = ((s32)q << 16) | (u16)f;
    }
    x = ((s32)xa << 16) | 0x8000;
    if (ya < 0) {
        x += step * -ya;
        ya = 0;
    }
    if (yb > cy1) yb = cy1;
    np--;
    if (xa < 0 || xa > 319 || xb < 0 || xb > 319) np += 3;
#define XF_SWAP(v) (((u32)(v) << 16) | ((u32)(v) >> 16))
    xf_rows(plane[0], plane[1], plane[2], XF_SWAP(x), XF_SWAP(step), muls16(ya, 40), yb - ya, np);
}

/* Blitter fill of a rectangle in place: words [wx0, wx0+ww), rows [y0, y0+h).
 * Exclusive: the pixels of one side are left out, so neighbouring shapes in
 * different planes do not overlap. */
#define XF_INCL 0x000a          /* IFE | DESC */
#define XF_EXCL 0x0012          /* EFE | DESC */
static void xf_fill(u8 *plane, int bpr, int wx0, int ww, int y0, int h, int mode)
{
    u8 *last;
    if (h <= 0 || ww <= 0)
        return;
    last = plane + muls16(y0 + h - 1, bpr) + (wx0 + ww - 1) * 2;
    k_wait_blitter();
    BLTCON0 = 0x09f0;
    BLTCON1 = mode;
    BLTAFWM = 0xffff;
    BLTALWM = 0xffff;
    BLTAPT = (u32)last;
    BLTDPT = (u32)last;
    BLTAMOD = bpr - 2 * ww;
    BLTDMOD = bpr - 2 * ww;
    BLTSIZE = (h << 6) | ww;
}

#endif
