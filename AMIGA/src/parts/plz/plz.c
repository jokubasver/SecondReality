/*
 * PLZPART - the copper plasma (PLZPART/PLZ.C, ASMYT.ASM, COPPER.ASM).
 *
 * Amiga version: the plasma is a copper chunky screen, 40 cells of 8
 * pixels per line written as 12 bit colours into COLOR00, so the 256
 * colour gradients of the original survive.  The original draws its two
 * plasmas (k and l parameter sets) as a checkerboard of single pixels
 * that the eye blends; here each cell is the average of both.  A row is
 * two lines, the second 4 pixels to the side, which softens the cells.
 * The plasma moves slowly, so an update redraws every other row in the
 * displayed list; only while it drops down the screen or fades are the
 * lists double buffered.
 * Palette changes drop the plasma down the screen and fade the next one
 * in, timed by the music as before.
 */
#include "kernel.h"
#include "plz_data.h"

#define LINE0 0x48
#define NLINES 200
#define LSLOT 172                       /* bytes per copper line */
#define PLINES 140                      /* plasma lines */
#define PTOP 30                         /* top line of the plasma */
#define HPOS 0x38

void plz_k(const u16 *p1, const s16 *ta, u16 *buf, const s16 *tb,
           const u16 *p2, const u16 *pal);
void plz_l(const u16 *p1, const s16 *ta, u16 *cop, const u16 *buf,
           const s16 *tb, const u16 *p2, const u16 *pal);
void cube_main(void);

static u32 *cop[2];
static u8 *lines[2];                    /* first line slot */
static int back;                        /* list being drawn */
static u16 coltab[257], coltab2[257];   /* half colours for the k and l plasma */
static u16 bg = 0xfff;               /* palette colour 0: outside the plasma */

/* plasma parameters (moved every 70 Hz frame by the copper routine) */
static s16 k1 = 3500, k2 = 2300, k3 = 3900, k4 = 3670;
static s16 l1 = 1000, l2 = 2000, l3 = 3000, l4 = 4000;
static s16 ik[4], il[4];
static const s16 inittable[6][8] = {
    {1000, 2000, 3000, 4000, 3500, 2300, 3900, 3670},
    {1000, 2000, 4000, 4000, 1500, 2300, 3900, 1670},
    {3500, 1000, 3000, 1000, 3500, 3300, 2900, 2670},
    {1000, 2000, 3000, 4000, 3500, 2300, 3900, 3670},
    {1000, 2000, 3000, 4000, 3500, 2300, 3900, 3670},
    {1000, 2000, 3000, 4000, 3500, 2300, 3900, 3670}};
static const s32 timetable[6] = {
    64 * 6 * 2 - 45, 64 * 6 * 4 - 45, 64 * 6 * 5 - 45, 64 * 6 * 6 - 45, 64 * 6 * 7 + 90, 0};

/* copper "drop" and palette fade state (COPPER.ASM do_drop) */
static int cop_drop, top = PTOP, curpal, newpal;
static u16 fade[768];                   /* 8.8 fixed point, like fadepal */
static const u8 *fadesrc;
static int fadeneg;                     /* first palette: fades from white */

static void set_coltab(void)
{
    int i;
    /* half of the 6 bit colours in 4 bits, one table rounded down and the
     * other to the nearest, so that the sum reaches 15 */
    for (i = 0; i < 256; i++) {
        const u16 *f = fade + i * 3;
        int r = (f[0] >> 8) & 63, g = (f[1] >> 8) & 63, b = (f[2] >> 8) & 63;
        coltab[i] = ((r >> 3) << 8) | ((g >> 3) << 4) | (b >> 3);
        coltab2[i] = (((r + 4) >> 3) << 8) | (((g + 4) >> 3) << 4) | ((b + 4) >> 3);
    }
    coltab[256] = coltab[0];
    coltab2[256] = coltab2[0];
}

static void fade_step(void)
{
    int i;
    for (i = 0; i < 768; i++) {
        int p = fadesrc[i];
        fade[i] += fadeneg ? (u16)((p - 63) * 2) : (u16)(p * 8);
    }
}

/* one 70 Hz frame of the copper interrupt */
static void tick70(void)
{
    k1 = (k1 - 3) & 4095; k2 = (k2 - 2) & 4095; k3 = (k3 + 1) & 4095; k4 = (k4 + 2) & 4095;
    l1 = (l1 - 1) & 4095; l2 = (l2 - 2) & 4095; l3 = (l3 + 2) & 4095; l4 = (l4 + 3) & 4095;
    top = PTOP;
    if (!cop_drop) return;
    cop_drop++;
    if (cop_drop <= 64) {
        int c = cop_drop;
        top = ((c * c / 4 * 43 / 128 + 60) / 2) & ~1;    /* whole rows */
        return;
    }
    /* the fade ends after step 96 (or 255 for the first palette, which
     * starts at 128): running on to 255 wrapped every colour around */
    if (cop_drop >= 256 || (cop_drop < 128 && cop_drop > 64 + 32)) { cop_drop = 0; return; }
    if (cop_drop == 65) {
        top = NLINES;                   /* hidden for a frame */
        k1 = ik[0]; k2 = ik[1]; k3 = ik[2]; k4 = ik[3];
        l1 = il[0]; l2 = il[1]; l3 = il[2]; l4 = il[3];
        return;
    }
    fade_step();
    newpal = 1;
}

/* one row (two lines): y = line of the original (280 lines), sampled in the
 * middle of the two staggered cells (column 2x + 1.5 of the original) */
static void row(int y, u16 *ln)
{
    static u16 buf[40];
    int R = k2 + y + 320, S2 = k3 + 2 * y + 320, Q = k4 + y;
    plz_k(pw + ((k1 + 10 * R) & 4095), ta + R - 6, buf, tb + Q + 72, pw + S2 + Q / 12, coltab);
    R = l2 + y + 320; S2 = l3 + 2 * y + 320; Q = l4 + y;
    plz_l(pw + ((l1 + 10 * R) & 4095), ta + R - 6, ln, buf, tb + Q + 72, pw + S2 + Q / 12, coltab2);
}

/* the blend of both plasmas into list k, every step'th row from first */
static void draw(int k, int first, int step)
{
    int l;
    u8 *ln = lines[k] + (top + 2 * first) * LSLOT;
    for (l = top + 2 * first; l < top + PLINES && l < NLINES; l += 2 * step, ln += 2 * step * LSLOT)
        row(2 * (l - top) + 1, (u16 *)ln);
}

static void clear_lines(int a, int b)
{
    int l, x, k;
    if (a < 0) a = 0;
    if (b > NLINES) b = NLINES;
    for (k = 0; k < 2; k++)
        for (l = a; l < b; l++) {
            u16 *p = (u16 *)(lines[k] + l * LSLOT) + 3;
            for (x = 0; x < 40; x++, p += 2)
                *p = bg;
        }
}

static u32 *hdrcol[2];

static void set_bg(u16 c)
{
    int l, k;
    bg = c;
    for (k = 0; k < 2; k++) {
        hdrcol[k][0] = CMOVE(R_COLOR00, c);
        for (l = 0; l < NLINES; l++)
            ((u16 *)(lines[k] + l * LSLOT))[41 * 2 + 1] = c;
    }
    clear_lines(0, top);
    clear_lines(top + PLINES, NLINES);
}

void part_main(void)
{
    u32 *c;
    int i, k, ttptr = 0, oldtop = PTOP, first = 0, full = 2;
    u32 t0, ph = 0;
    for (k = 0; k < 2; k++) {
        cop[k] = k_alloc(32 * 4 + NLINES * LSLOT + 16);
        c = cop[k];
        *c++ = CMOVE(R_DIWSTRT, 0x2c81);
        *c++ = CMOVE(R_DIWSTOP, 0x2cc1);
        *c++ = CMOVE(R_DDFSTRT, 0x0038);
        *c++ = CMOVE(R_DDFSTOP, 0x00d0);
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        hdrcol[k] = c;
        *c++ = CMOVE(R_COLOR00, 0xfff);
        *c++ = CWAIT(LINE0 - 1, 0x07);
        lines[k] = (u8 *)c;
        for (i = 0; i < NLINES; i++) {
            int x;
            *c++ = CWAIT((LINE0 + i) & 0xff, HPOS + (i & 1) * 2);
            for (x = 0; x < 40; x++)
                *c++ = CMOVE(R_COLOR00, 0xfff);
            *c++ = CMOVE(R_COLOR00, 0xfff);         /* border colour */
            *c++ = (LINE0 + i == 255) ? CWAIT_PAL : CMOVE(0x1fe, 0);
        }
        *c++ = CEND;
    }
    for (i = 0; i < 4; i++) {
        ik[i] = inittable[0][4 + i];
        il[i] = inittable[0][i];
    }
    /* the zoomer ended on white */
    for (i = 0; i < 257; i++)
        coltab[i] = 0x777, coltab2[i] = 0x888;
    k_set_copper(cop[0]);
    back = 1;
    while (!k_exit() && k_mus_plus() < 0 && !k_mus_after(62, 0))
        k_waitvbl();
    k_mus_frame = 0;
    /* first palette: from white (the 6 bit wrap of the original) */
    memset(fade, 0, sizeof(fade));
    fadesrc = plzpal;
    fadeneg = 1;
    cop_drop = 128;
    curpal = 1;
    t0 = k_frames;
    for (;;) {
        u32 now;
#ifdef CUBE_ONLY
        break;                          /* test builds: XDEFS=CUBE_ONLY */
#endif
        if (k_exit()) break;
        if (k_mus_frame > timetable[ttptr]) {
            memset(fade, 0, sizeof(fade));
            fadesrc = plzpal + 768 * curpal++;
            fadeneg = 0;
            cop_drop = 1;
            ttptr++;
            for (i = 0; i < 4; i++) {
                il[i] = inittable[ttptr][i];
                ik[i] = inittable[ttptr][4 + i];
            }
        }
        if (curpal == 5 && cop_drop > 64) break;
        /* advance the 70 Hz copper routine */
        now = (k_frames - t0) * 7 / 5;
        while (ph < now) {
            tick70();
            ph++;
        }
        if (newpal) {
            set_coltab();
            newpal = 0;
            full = 1;                   /* no stripes of old and new colours */
            if (coltab[0] + coltab2[0] != bg)
                set_bg(coltab[0] + coltab2[0]);
        }
        if (top > oldtop)
            clear_lines(oldtop, top);
        if (top < oldtop)
            clear_lines(PTOP + PLINES, NLINES);
        if (top != oldtop)
            full = 2;                   /* the whole picture into both lists */
        if (full) {
            full--;
            draw(back, 0, 1);
            k_set_copper(cop[back]);
            back ^= 1;
        } else {
            draw(back ^ 1, first, 2);
            first ^= 1;
        }
        oldtop = top;
        k_waitvbl();
    }
    set_bg(0);
    clear_lines(0, NLINES);
    k_waitvbl();
    cube_main();
}
