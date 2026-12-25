/*
 * JPLOGO - the picture slides in, then bounces like jelly (JPLOGO/JP.C).
 *
 * Amiga version: for the bounce the picture is stored at 13 widths, 5
 * pixels apart (100 rows each), at rest at its own width with all 200
 * rows; per display line the copper sets the bitplane modulos, which jump
 * to any row of any width.  Two sprites that the copper moves on every line
 * draw the frame and cut off what is too wide, so the outline is exact.  All
 * of it comes from tables: 50 frames a second.
 */
#include "kernel.h"
#include "jplogo_data.h"

#define LINE0 0x48
#define PSTRIDE (NV * 32)       /* plane stride inside a row group */

#define EMPTY(f) (((f) ? EGROUP : BEGROUP) * GROUP)
#define XSC0 -5                 /* amounts of bulging that occur */
#define XSCS 16
#define WMIN 165                /* and widths */
#define WMAX 224
/* the copper list has 9 instructions for each line: a wait, both modulos,
 * and place and data of both sprites */
#define LINEW 18
#define M_MOD 3                 /* words of the values in it */
#define M_POS0 7
#define M_CTL0 9
#define M_POS1 13
#define M_CTL1 15

struct width { u16 add, pos0, ctl0, pos1, ctl1; };
struct look { const u16 *place, *width; const struct width *widths; };
void jp_lines(const struct look *k, u16 *cop, u32 row, u32 step, int n, int prev);

static u32 *cop[2];
static u32 *ptrs[2];
static u16 *mods[2];
static s16 framey1[201], framey2[201];
/* where the picture's rows are in jpic (lower words: the modulos only need
 * the differences, which are within +-32 KB), the full picture's and those
 * for the bounce; the widths: the version to use (offset in the row) and
 * the sprites' places; and for each amount of bulging the rows' widths
 * (byte offsets in widths) */
static u16 fullrow[200], bncrow[200], fullwidth[200], *bulge;
static struct width widths[WMAX - WMIN + 2];
static u8 have[XSCS];

static inline s16 divs16(s32 n, s16 d)
{
#ifdef __m68k__
    __asm__("divs.w %2,%0" : "=d"(n) : "0"(n), "d"(d) : "cc");
    return (s16)n;
#else
    return n / d;
#endif
}

static void set_width(struct width *t, int a, int add)
{
    /* the frame is 2 pixels wide on the left and 1 on the right */
    int x0 = 160 + ((256 - a) >> 1), x1 = x0 + a - 1;
    x0 -= 14;
    t->add = add;
    t->pos0 = x0 >> 1;
    t->ctl0 = x0 & 1;
    t->pos1 = x1 >> 1;
    t->ctl1 = x1 & 1;
}

/* the rows' widths for bulging x */
static const u16 *row_widths(int x)
{
    u16 *t = bulge + x * 200;
    if (!have[x]) {
        int i, xsc = x + XSC0;
        have[x] = 1;
        for (i = 0; i < 200; i++) {
            int a = 184 + divs16(jsin[divs16(i * 64, 25) & 1023] * xsc + 32, 64);
            if (a < WMIN) a = WMIN;
            if (a > WMAX) a = WMAX;
            t[i] = mulu16(a - WMIN, sizeof(struct width));
        }
    }
    return t;
}

static u16 *no_lines(u16 *m, int n)
{
    for (; n > 0; n--, m += LINEW) {
        m[M_MOD] = m[M_MOD + 2] = -32;
        m[M_POS0] = m[M_CTL0] = m[M_POS1] = m[M_CTL1] = 0;
    }
    return m;
}

/* Shows the lines from top on with the picture from row on (16.16, * 2), n
 * lines, step apart; the other lines are empty.  x: its bulging, or < 0 for
 * the picture at rest. */
static void make(int b, int x, int top, int n, u32 row, u32 step)
{
    struct look k;
    u16 *m = mods[b];
    u32 a = 0;
    int p, end = EMPTY(x < 0);
    k.place = x < 0 ? fullrow : bncrow;
    k.width = x < 0 ? fullwidth : row_widths(x);
    k.widths = widths;
    /* the empty rows above are a zero group in front of the picture, those
     * below one behind it: a line can only jump +-32 KB */
    if (!top && n) {
        int r = row >> 17;
        a = x < 0 ? (FGROUP0 + divs16(r, NV)) * GROUP : (1 + (r >> 1)) * GROUP;
        a += (u16)(k.place[r] - (u16)a) + ((const struct width *)((const u8 *)widths + k.width[r]))->add;
    } else if (!top)
        a = end;
    m = no_lines(m, top);
    if (n) {
        /* (it also sets the modulo of the line above) */
        jp_lines(&k, m, row, step, n, 32);
        m += n * LINEW;
        n = 200 - top - n;
        if (n) {
            /* jp_lines leaves where the last line ends in its modulo */
            m[M_MOD - LINEW] = m[M_MOD + 2 - LINEW] = end - m[M_MOD - LINEW];
            no_lines(m, n);
        }
    } else if (top < 200)
        no_lines(m, 200 - top);
    /* (behind jp_lines: "the line above" the first is in here) */
    a += (u32)jpic;
    for (p = 0; p < 5; p++, a += PSTRIDE) {
        ptrs[b][p * 2] = CMOVE(R_BPL1PTH + p * 4, a >> 16);
        ptrs[b][p * 2 + 1] = CMOVE(R_BPL1PTH + p * 4 + 2, a & 0xffff);
    }
}

static void calc_frames(void)
{
    int frame, halt = 0, a = 0, la, mika = 1;
    int y1 = 0, y1a = 500, y2 = 399 * 16, y2a = 500;
    for (frame = 0; frame < 200; frame++) {
        if (!halt) {
            y1 += y1a;
            y2 += y2a;
            y2a += 16;
            if (y2 > 400 * 16) {
                y2 -= y2a;
                y2a = -y2a * mika / 8;
                if (mika < 4) mika += 3;
            }
            y1a += 16;
            la = a;
            a = (y2 - y1) - 400 * 16;
            if ((a & 0x8000) ^ (la & 0x8000))
                y1a = y1a * 7 / 8;
            y1a += a / 8;
            y2a -= a / 8;
        }
        if (frame > 90) {
            if (y2 >= 399 * 16) {
                y2 = 400 * 16;
                halt = 1;
            } else
                y2a = 8;
            y1 = y2 - 400 * 16;
        }
        framey1[frame] = y1;
        framey2[frame] = y2;
    }
    framey1[200] = framey1[199];
    framey2[200] = framey2[199];
}

void part_main(void)
{
    u32 *c, t0;
    int i, b = 0, l, frame;
    calc_frames();
    for (i = 0; i < 200; i++) {
        fullrow[i] = (FGROUP0 + divs16(i, NV)) * GROUP + (i % NV) * 32;
        bncrow[i] = (1 + (i >> 1)) * GROUP;
        fullwidth[i] = (WMAX - WMIN + 1) * sizeof(struct width);
    }
    set_width(widths + WMAX - WMIN + 1, 184, 0);
    for (i = WMIN; i <= WMAX; i++)
        set_width(widths + i - WMIN, i, divs16(i - WID0 + WIDSTEP - 1, WIDSTEP) * 32);
    bulge = k_alloc_fast(XSCS * 400);
    for (i = 0; i < 2; i++) {
        cop[i] = k_alloc((64 + 200 * LINEW / 2) * 4);
        c = cop[i];
        /* 256 pixels wide, lines LINE0..LINE0+199 (the bitplane DMA
         * starts with the window, using the pointers set above it) */
        *c++ = CMOVE(R_DIWSTRT, (LINE0 << 8) | 0xa1);
        *c++ = CMOVE(R_DIWSTOP, (((LINE0 + 200) & 0xff) << 8) | 0xa1);
        *c++ = CMOVE(R_DDFSTRT, 0x0048);
        *c++ = CMOVE(R_DDFSTOP, 0x00c0);
        *c++ = CMOVE(R_BPLCON1, 0);
        *c++ = CMOVE(R_BPLCON2, 0x24);          /* sprites in front */
        *c++ = CMOVE(R_SPR0DATB, 0x0003);
        *c++ = CMOVE(R_SPR1DATB, 0x8000);
        *c++ = CMOVE(R_BPLCON0, 0x5200);
        for (l = 0; l < 32; l++)
            *c++ = CMOVE(R_COLOR00 + l * 2, (((jpal[l * 3] >> 2) << 8) | ((jpal[l * 3 + 1] >> 2) << 4) | (jpal[l * 3 + 2] >> 2)));
        ptrs[i] = c;
        for (l = 0; l < 10; l++)
            *c++ = CMOVE(0x1fe, 0);
        mods[i] = (u16 *)c;
        for (l = 0; l < 200; l++) {
            if (LINE0 + l == 256) {
                /* the PAL wrap wait replaces this line's WAIT */
                *c++ = CWAIT_PAL;
            } else
                *c++ = CWAIT((LINE0 + l) & 0xff, 0x07);
            *c++ = CMOVE(R_BPL1MOD, 0);
            *c++ = CMOVE(R_BPL2MOD, 0);
            *c++ = CMOVE(R_SPR0POS, 0);
            *c++ = CMOVE(R_SPR0CTL, 0);
            *c++ = CMOVE(R_SPR0DATA, 0xfffc);
            *c++ = CMOVE(R_SPR1POS, 0);
            *c++ = CMOVE(R_SPR1CTL, 0);
            *c++ = CMOVE(R_SPR1DATA, 0x7fff);
        }
        *c++ = CWAIT((LINE0 + 200) & 0xff, 0x07);
        *c++ = CMOVE(R_SPR0CTL, 0);             /* (no more sprites) */
        *c++ = CMOVE(R_SPR1CTL, 0);
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        *c++ = CEND;
    }
    /* slide in from the top: memory row y/64 (400 line units) at line 0 */
    {
        int y = 400 * 64, a = 64;
        u32 ph = 0, now;
        t0 = k_frames;
        while (y > 0 && !k_exit()) {
            now = (k_frames - t0) * 7 / 5;
            while (ph < now && y > 0) {
                ph++;
                y -= a;
                a += 6;
                if (y < 0) y = 0;
            }
            l = y >> 7;
            if (l > 200) l = 200;
            make(b, -1, 0, 200 - l, (u32)l << 17, 0x20000);
            k_set_copper(cop[b]);
            k_waitvbl();
            b ^= 1;
        }
    }
    i = 0;
    while (!k_exit() && k_mus_plus() < 4 && !k_mus_after(98, 4))
        if (i < XSCS)
            row_widths(i++);
        else
            k_waitvbl();
    /* the bounce */
    t0 = k_frames;
    for (;;) {
        int y1, y2, x, f4;
        frame = (k_frames - t0) * 7 / 5;
        if (frame >= 700 || k_exit()) break;
        f4 = frame > 511 ? 511 : frame;
        {
            int bb = f4 >> 2, cc = f4 & 3, dd = 3 - cc;
            y1 = divs16(framey1[bb] * dd + framey1[bb + 1] * cc, 3) >> 4;
            y2 = divs16(framey2[bb] * dd + framey2[bb + 1] * cc, 3) >> 4;
        }
        x = ((400 - (y2 - y1)) >> 3) - XSC0;
        if (x < 0) x = 0;
        if (x > XSCS - 1) x = XSCS - 1;
        if (x == -XSC0 && !y1) x = -1;          /* at rest: full resolution */
        {
            /* the lines l with y1 <= 2 l < y2, and 400 rows * 2 / height
             * in 16.16 for 2 of it */
            int top = (y1 + 1) >> 1, end = (y2 + 1) >> 1, h = y2 - y1;
            u32 step = 0, row = 0;
            if (top < 0) top = 0;
            if (end > 200) end = 200;
            if (end <= top || h <= 0)
                top = end = 200;
            else {
                /* 800 / h, 16 bits of it at a time (h > 12) */
                u32 q = 800, r;
                __asm__("divu.w %1,%0" : "+d"(q) : "d"((u16)h) : "cc");
                r = q & 0xffff0000;
                __asm__("divu.w %1,%0" : "+d"(r) : "d"((u16)h) : "cc");
                step = q << 16 | (u16)r;
                l = top * 2 - y1;               /* from the picture's top */
                row = mulu16(step >> 16, l) << 15;
                row += mulu16(step, l) >> 1;
            }
            make(b, x, top, end - top, row, step);
        }
        k_set_copper(cop[b]);
        k_waitvbl();
        b ^= 1;
    }
    /* fade to white (U2E.C does this after the music change) */
    t0 = k_frames;
    for (;;) {
        int f = (k_frames - t0) * 7 / 5, k;
        if (f > 33 || k_exit()) break;
        for (l = 0; l < 32; l++)
            for (k = 0; k < 2; k++) {
                int c[3], j;
                for (j = 0; j < 3; j++) {
                    c[j] = jpal[l * 3 + j] + f * 2;
                    if (c[j] > 63) c[j] = 63;
                }
                cop[k][9 + l] = CMOVE(R_COLOR00 + l * 2, ((c[0] >> 2) << 8) | ((c[1] >> 2) << 4) | (c[2] >> 2));
            }
        k_waitvbl();
    }
}
