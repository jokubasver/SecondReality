/*
 * 3DSINFLD - flight over a landscape of sine waves (COMAN/MAIN.C, the
 * generated ray marcher THELOOP.INC from DOLOOP.C).
 *
 * Amiga version: a copper chunky screen of 40 x 70 cells (8x2 pixels) in
 * 12 bit colour; each column is ray marched through the two wave height
 * tables in 58 steps (192 in the original, its far half doubled).  The
 * second line of a cell is 4 pixels to the side and rounds the colour the
 * other way, which hides the cells.  Double buffered.
 */
#include "kernel.h"
#include "coman_data.h"

#define LINE0 0x48
#define LSLOT 172
#define NSLOT 360               /* 200 lines + room below for the rise */
#define TOP0 52                 /* landscape top line (vbuf row 60) */

void vox_col(int x, int y, int xs, int ys, u16 *cell, u16 *top,
             const s16 *w1mid, const s16 *w2mid, const u32 *cols, s32 dir, s32 height);

#define DIR (-(200 - 70) * 2560L)

static u32 coltab[128];         /* colours for the two lines of a cell */

void part_main(void)
{
    u32 *cop[2], *c;
    u8 *linesb[2], *lines;
    int oldtop[2] = {-1, -1}, b, i, a, startrise = 160, frame = 0, rot = 0, rot2 = 0;
    int xwav = 0, ywav = 0, top;
    u32 t0, ph = 0, cam = 0;
    int rsin = 0, rcos = 0, rsin2 = 0, rcos2 = 0;
    for (i = 0; i < 128; i++) {
        u32 v = 0, w = 0;
        for (a = 0; a < 3; a++) {
            int p = cpal[i * 3 + a], q = (p + 2) >> 2;
            v = (v << 4) | (p >> 2);
            w = (w << 4) | (q > 15 ? 15 : q);
        }
        coltab[i] = (v << 16) | w;
    }
    for (b = 0; b < 2; b++) {
        cop[b] = k_alloc(8 * 4 + NSLOT * LSLOT);
        c = cop[b];
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        *c++ = CMOVE(R_COLOR00, 0);
        linesb[b] = (u8 *)c;
        for (i = 0; i < NSLOT; i++) {
            int k;
            /* slots from line 200 on are never executed (after CEND) */
            *c++ = CWAIT((LINE0 + i) & 0xff, 0x3a + (i & 1) * 2);
            for (k = 0; k < 40; k++)
                *c++ = CMOVE(R_COLOR00, 0);
            *c++ = CMOVE(R_COLOR00, 0);
            *c++ = i == 199 ? CEND : (LINE0 + i == 255) ? CWAIT_PAL : CMOVE(0x1fe, 0);
        }
    }
    k_set_copper(cop[0]);
    b = 1;
    k_waitvbl();
    while (!k_exit() && k_mus_plus() < 0 && !k_mus_after(93, 0))
        k_waitvbl();
    t0 = k_frames;
    for (;;) {
        u32 now = (k_frames - t0) * 7 / 5;
        int mp = k_mus_plus();
        if (k_exit() || frame >= 4444) break;
        if (mp > -8 && mp < 0) break;
        /* 70 Hz: rise at the start, sink at the end */
        while (ph < now) {
            ph++;
            frame++;
            if (mp > -30 && mp < 0) {
                if (startrise < 160) startrise++;
            }
            if (frame < 400 && startrise > 0)
                startrise--;
        }
        /* camera: the original moves once per drawn frame (35 Hz) */
        while (cam < now / 2) {
            int r;
            cam++;
            rot2 += 4;
            rot += csin[rot2 & 1023] / 15;
            r = rot >> 3;
            rsin = csin[r & 1023];
            rcos = csin[(r + 256) & 1023];
            rsin2 = csin[(r + 177) & 1023];
            rcos2 = csin[(r + 177 + 256) & 1023];
            xwav += (160 * rsin / 256) * 4;
            ywav += (160 * rcos2 / 256) * 4;
        }
        lines = linesb[b];
        top = TOP0 + startrise;
        if (top > oldtop[b]) {
            /* the landscape sinks: blank the lines it left */
            int l, k;
            for (l = oldtop[b] < 0 ? 0 : oldtop[b]; l < top && l < 200; l++) {
                u16 *p = (u16 *)(lines + l * LSLOT) + 3;
                for (k = 0; k < 40; k++, p += 2)
                    *p = 0;
            }
        }
        oldtop[b] = top;
        for (a = 0; a < 40; a++) {
            int x = 4 * a + 3 - 80;
            int xa = (x * rcos + 160 * rsin) / 256;
            int ya = (160 * rcos2 - x * rsin2) / 256;
            u16 *bottom = (u16 *)(lines + (top + 138) * LSLOT) + 3 + 2 * a;
            u16 *ctop = (u16 *)(lines + top * LSLOT) + 3 + 2 * a;
            xa &= ~1;
            ya &= ~1;
            /* the first round of the march adds two steps */
            vox_col(((xwav & ~1) + xa * (FIRST - 1)) ^ 0x8000, ((ywav & ~1) + ya * (FIRST - 1)) ^ 0x8000, xa * 2, ya * 2,
                    bottom, ctop, (const s16 *)((const u8 *)w1dta + 32768),
                    (const s16 *)((const u8 *)w2dta + 32768), coltab, DIR, DIR * FIRST);
        }
        k_set_copper(cop[b]);
        k_waitvbl();
        b ^= 1;
    }
    k_set_copper(k_empty_copper);
    k_waitvbl();
}
