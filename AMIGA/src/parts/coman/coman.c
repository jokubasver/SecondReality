/*
 * 3DSINFLD - flight over a landscape of sine waves (COMAN/MAIN.C, the
 * generated ray marcher THELOOP.INC from DOLOOP.C).
 *
 * Amiga version: a copper chunky screen of 40 columns, cells of 8x2 pixels
 * in 12 bit colour; each column is ray marched through the two wave height
 * tables.  The steps grow with the distance (2, 4, 6; the original's 1 and
 * 2).  The second line of a cell is 4 pixels to the side and rounds the
 * colour the other way, which hides the cells.
 * Every second column is drawn in each frame, in the list on the screen: the
 * flight moves 50 times a second, neighbouring columns are 1/50 s apart.
 */
#include "kernel.h"
#include "coman_data.h"

#define LINE0 0x48
#define LSLOT 176               /* bytes per line in the copper list */
#define NL (2 * ROWS)           /* lines the landscape can reach */
#define TOP0 (190 - NL)         /* where they are (vbuf row 60) */
#define COLS 40

struct view {
    s32 xa, ya, dxa, dya;
    s16 x, y;
    const s16 *w1mid, *w2mid;
    const u16 *cols;
};
struct col { u16 *bottom, *end; s16 first; };
void vox(struct view *v, struct col *c, int n);

static u8 *lines;

/* The landscape's lines from screen line top on (0..199 are shown).  The list
 * ends after 199, or before the first line when all of them are below.  (A
 * line's last MOVEs come so late that the copper is already in the next one
 * when it gets to its WAIT, also after line 255; only when the first line is
 * further down it has to wait for the end of 255.) */
static void place(int top)
{
    static int old;
    int i, y, d = top - old;
    u8 *p = lines;
    for (i = 0; i < NL; i++, p += LSLOT)
        *p += d;                        /* the line it waits for */
    for (i = 0; i < 2; i++) {
        y = 199 - old;
        if (y >= 0 && y < NL) *(u32 *)(lines + y * LSLOT + LSLOT - 4) = i ? CEND : CMOVE(0x1fe, 0);
        old = top;
    }
    ((u32 *)lines)[-1] = top > 199 ? CEND : top > 255 - LINE0 ? CWAIT_PAL : CMOVE(0x1fe, 0);
}

void part_main(void)
{
    static struct view v;
    static struct col col[COLS];
    u32 *cop, *c, t0, last, ph = 0;
    u8 *cols;
    int i, a, half = 0, startrise = 160, shown = 160, frame = 0;
    s32 rot = 0, rot2 = 0, xwav = 0, ywav = 0;      /* 16.16 */
    cols = k_alloc_fast(NCOL * 64);
    for (i = 0; i < NCOL; i++)
        *(u32 *)(cols + i * 64) = *(const u32 *)(ccol + i * 2);
    v.cols = (const u16 *)(cols - COL0 * 64);
    v.w1mid = (const s16 *)((const u8 *)w1 + 32768);
    v.w2mid = (const s16 *)((const u8 *)w2 + 32768);
    cop = c = k_alloc(5 * 4 + NL * LSLOT);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *c++ = CMOVE(R_COLOR00, 0);
    /* (the lines are moved while it waits here) */
    *c++ = CWAIT(LINE0 + TOP0 - 2, 0x06);
    *c++ = CMOVE(0x1fe, 0);
    lines = (u8 *)c;
    for (i = 0; i < NL; i++) {
        *c++ = CWAIT((LINE0 + i) & 0xff, 0x3a + (i & 1) * 2);
        for (a = 0; a < COLS + 1; a++)
            *c++ = CMOVE(R_COLOR00, 0);
        *c++ = CMOVE(0x1fe, 0);
        *c++ = CMOVE(0x1fe, 0);
    }
    *c++ = CEND;
    for (a = 0; a < COLS; a++)
        col[a].bottom = col[a].end = (u16 *)(lines + (NL - 2) * LSLOT) + 3 + 2 * a;
    place(TOP0 + startrise);
    k_set_copper(cop);
    k_waitvbl();
    while (!k_exit() && k_mus_plus() < 0 && !k_mus_after(93, 0))
        k_waitvbl();
    t0 = last = k_frames;
    for (;;) {
        u32 f = k_frames, now = (f - t0) * 7 / 5;
        int mp = k_mus_plus(), r;
        s32 rsin, rcos, rsin2, rcos2;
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
        if (startrise != shown) {
            if (!shown)
                k_waitvbl();            /* (else it has just come) */
            place(TOP0 + (shown = startrise));
        }
        /* camera: the original moves once per drawn frame (35 Hz), here it
         * is 0.7 of that per 50 Hz frame */
        for (; last < f; last++) {
            rot2 += (s32)(4 * 0.7 * 65536);
            rot += csin[(rot2 >> 16) & 1023] * (s32)(65536 * 0.7 / 15);
            r = rot >> 19;
            xwav += csin[r & 1023] * (s32)(160 * 4 * 0.7 * 256);
            ywav += csin[(r + 177 + 256) & 1023] * (s32)(160 * 4 * 0.7 * 256);
        }
        r = rot >> 19;
        rsin = csin[r & 1023];
        rcos = csin[(r + 256) & 1023];
        rsin2 = csin[(r + 177) & 1023];
        rcos2 = csin[(r + 177 + 256) & 1023];
        v.x = (xwav >> 16) & ~1;
        v.y = (ywav >> 16) & ~1;
        a = 4 * half + 3 - 80;
        v.xa = (a * rcos + 160 * rsin) * 256;
        v.ya = (160 * rcos2 - a * rsin2) * 256;
        v.dxa = 8 * 256 * rcos;
        v.dya = -8 * 256 * rsin2;
        /* the tables are addressed from their middle */
        v.x ^= 0x8000;
        v.y ^= 0x8000;
        vox(&v, col + half, COLS / 2);
        half ^= 1;
        /* (a late half is no reason to wait for another frame) */
        if (k_frames == f || startrise != 0)
            k_waitvbl();
#ifdef FPSSTAT
        else
            k_stat(1);
#endif
    }
    k_set_copper(k_empty_copper);
    k_waitvbl();
}
