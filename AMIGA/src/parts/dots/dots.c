/*
 * MINVBALL - balls fountaining and bouncing on a floor (DOTS/MAIN.C, ASM.ASM).
 *
 * Amiga version: 5 interleaved bitplanes; plane 0 holds the ball centres
 * and the shadows, planes 1-4 the depth shade of the ball, so a ball costs
 * a few long ORs.  The floor gradient is COLOR00 changed by the copper.
 * Triple buffered: the blitter clears the last shown screen while the CPU
 * draws the next.  The physics runs at the original 70 Hz.
 */
#include "kernel.h"
#include "dots_data.h"

#define DOTN 512
#define LINE0 0x48
#define ROW 210                 /* 5 planes x 42 bytes */
#define NROWS 202
#define BUFSZ (ROW * NROWS)

/* gravity for n phases: ball b gets n steps, or n + 1 - spawn[b] when it
 * was dropped in phase spawn[b] */
void dots_phys(s16 *dots, int count, const u8 *spawn, int n, int gravity, int gravd);
void dots_draw(const s16 *dots, const s16 *end, int sin98, int cos98,
               const s16 *dtab, const u32 *pat, u8 *const *row, u8 *buf);
extern const s16 dots_code[16];

static s16 dot[DOTN][4];        /* x, y, z, yadd */
static u16 dottaul[DOTN];
static u32 pat[48];
static u8 *row[3][NROWS];
static s16 dtab[DTABN][4];
static u8 *buf[3];
static u32 *cop[3];
static u16 *colp[3], *floorp[3];
/* 0..31 colours (6 bit), 32..131 floor lines (6 bit * 4) */
static u8 pal[132 * 3];
#define SC(a) ((a) < 96 ? 1 : 4)
/* colour code of each depth shade: the frequent ones need few planes */
static const u8 code[15] = {2, 8, 10, 9, 1, 3, 6, 4, 7, 13, 5, 14, 15, 12, 11};
static u32 seed = 1;
static u8 spawn[DOTN];          /* phase (1..) a ball was dropped in, 0 = none */

static int rnd(void)            /* MSC rand() */
{
    seed = seed * 214013 + 2531011;
    return (seed >> 16) & 0x7fff;
}

static int isin(int d) { return dsin[d & 1023]; }
static int icos(int d) { return dsin[(d + 256) & 1023]; }

static void setpal(const u8 *p)
{
    int i, b, k;
    /* the floor has only a few of the Amiga's greys: spread the rounding
     * error over the lines, a third of a step apart for red/green/blue */
    int e[3] = {0, 5, 10};
    for (i = 0; i < 132; i++, p += 3) {
        u16 v = 0;
        for (k = 0; k < 3; k++) {
            int t;
            if (i < 32)
                t = p[k] >> 2;
            else {
                t = p[k] ? p[k] + e[k] : 0;
                e[k] = t & 15;
                t >>= 4;
                if (t > 15) t = 15;
            }
            v = (v << 4) | t;
        }
        for (b = 0; b < 3; b++) {
            if (i < 32)
                colp[b][i * 2 + 1] = v;
            else
                floorp[b][(i - 32) * 4 + 3] = v;
        }
    }
}

void part_main(void)
{
    static const u8 cols[4][3] = {{0, 0, 0}, {4, 25, 30}, {8, 40, 45}, {16, 55, 60}};
    u8 pal2[132 * 3];
    u32 *c;
    int a, b, i, j = 0, f = 0, frame = 0, cur = 0;
    int dropper = 22000, grav = 3, gravd = 13, rot = 0, rots = 0, rota = -64;
    int rotsin = 0, rotcos = 0, gravity = 3, nph;
    u32 t0, ph;
    /* tables */
    for (a = 0; a < 16; a++) {
        pat[a] = 0x60000000u >> a;
        pat[16 + a] = 0xf0000000u >> a;
        pat[32 + a] = 0xc0000000u >> a;
    }
    for (a = 0; a < DTABN; a++) {
        int bp = (a * 8 + 4) * 8 / 9, sh = 100 + (dinv[a] >> 3), cc = (bp >> 8) - (43 + 20) / 2;
        cc = cc * 3 / 4 + 8;
        if (cc < 0) cc = 0; else if (cc > 15) cc = 15;
        cc = 15 - cc;
        if (cc > 14) cc = 14;
        dtab[a][0] = dinv[a];
        dtab[a][1] = dots_code[sh > 199 ? 0 : code[cc]];
        dtab[a][2] = (sh > 199 ? 199 : sh) * ROW - 32768;
    }
    /* palette: 1 shadow, 2c / 2c + 1 ball edge / centre of shade code c */
    for (a = 0; a < 15; a++)
        for (b = 2; b < 4; b++) {
            int cc = 100 + a * 9, n = 2 * code[a] + (b - 2);
            pal[n * 3] = cols[b][0];
            pal[n * 3 + 1] = cols[b][1] * cc / 256;
            pal[n * 3 + 2] = cols[b][2] * cc / 256;
        }
    for (a = 0; a < 100; a++) {
        int cc = 64 - 256 / (a + 4);
        cc = cc * cc / 64;
        pal[(32 + a) * 3] = pal[(32 + a) * 3 + 1] = pal[(32 + a) * 3 + 2] = cc;
    }
    pal[3] = pal[4] = pal[5] = pal[(32 + 23) * 3] / 4;     /* shadow: colour 87 */
    /* screens */
    for (i = 0; i < 3; i++) {
        buf[i] = k_alloc(BUFSZ);
        for (a = 0; a < NROWS; a++)
            row[i][a] = buf[i] + a * ROW;
        cop[i] = k_alloc((64 + 100 * 2) * 4);
        c = cop[i];
        *c++ = CMOVE(R_DIWSTRT, 0x2c81);
        *c++ = CMOVE(R_DIWSTOP, 0x2cc1);
        *c++ = CMOVE(R_DDFSTRT, 0x0038);
        *c++ = CMOVE(R_DDFSTOP, 0x00d0);
        *c++ = CMOVE(R_BPL1MOD, ROW - 40);
        *c++ = CMOVE(R_BPL2MOD, ROW - 40);
        *c++ = CMOVE(R_BPLCON1, 0);
        *c++ = CMOVE(R_BPLCON2, 0);
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        colp[i] = (u16 *)c;
        for (j = 0; j < 32; j++)
            *c++ = CMOVE(R_COLOR00 + j * 2, 0);
        for (j = 0; j < 5; j++) {
            u32 p = (u32)buf[i] + j * 42;
            *c++ = CMOVE(R_BPL1PTH + j * 4, p >> 16);
            *c++ = CMOVE(R_BPL1PTH + j * 4 + 2, p & 0xffff);
        }
        *c++ = CWAIT(LINE0, 0x07);
        *c++ = CMOVE(R_BPLCON0, 0x5200);
        floorp[i] = (u16 *)c;
        for (j = 0; j < 100; j++) {
            int l = LINE0 + 100 + j;
            /* line 256: the PAL wrap wait stands in for its WAIT */
            *c++ = l == 256 ? CWAIT_PAL : CWAIT(l & 0xff, 0x07);
            *c++ = CMOVE(R_COLOR00, 0);
        }
        /* (already past line 256: no PAL wrap wait here) */
        *c++ = CWAIT((LINE0 + 200) & 0xff, 0x07);
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        *c++ = CMOVE(R_COLOR00, 0);
        *c++ = CEND;
    }
    j = 0;
    for (a = 0; a < DOTN; a++) {
        dottaul[a] = a;
        dot[a][0] = 0;
        dot[a][1] = 2560 - dropper;
        dot[a][2] = 0;
        dot[a][3] = 0;
    }
    for (a = 0; a < 500; a++) {
        int x = rnd() % DOTN, y = rnd() % DOTN, d = dottaul[x];
        dottaul[x] = dottaul[y];
        dottaul[y] = d;
    }
    memset(pal2, 0, sizeof(pal2));
    setpal(pal2);
    k_set_copper(cop[0]);
    /* fade in (65 steps of 2 VGA frames) */
    t0 = k_frames;
    for (;;) {
        int s = 64 - (int)((k_frames - t0) * 7 / 5) / 2;
        if (s < 0) s = 0;
        for (a = 0; a < 132 * 3; a++)
            pal2[a] = pal[a] > s * SC(a) ? pal[a] - s * SC(a) : 0;
        setpal(pal2);
        k_waitvbl();
        if (!s || k_exit()) break;
    }
    t0 = k_frames;
    ph = 0;
    while (!k_exit() && frame < 2450) {
        u32 now = (k_frames - t0) * 7 / 5;
        a = k_mus_plus();
        if (a > -4 && a < 0) break;
        if (frame > 2300) setpal(pal2);
        /* the 70 Hz phases since the last update: the new balls first,
         * then the gravity for all of them in one pass (a ball dropped
         * in phase p gets the steps from p on) */
        nph = 0;
        while (ph < now && nph < 64) {
            ph++;
            frame++;
            if (frame == 500) f = 0;
            i = dottaul[j];
            if (++j >= DOTN) j = 0;
            if (frame < 500) {
                dot[i][0] = isin(f * 11) * 40;
                dot[i][1] = icos(f * 13) * 10 - dropper;
                dot[i][2] = isin(f * 17) * 40;
                dot[i][3] = 0;
            } else if (frame < 900) {
                dot[i][0] = icos(f * 15) * 55;
                dot[i][1] = dropper;
                dot[i][2] = isin(f * 15) * 55;
                dot[i][3] = -260;
            } else if (frame < 1700) {
                a = dsin[frame & 1023] / 8;
                dot[i][0] = icos(f * 66) * a;
                dot[i][1] = 8000;
                dot[i][2] = isin(f * 66) * a;
                dot[i][3] = -300;
            } else if (frame < 2360) {
                dot[i][0] = rnd() - 16384;
                dot[i][1] = 8000 - rnd() / 2;
                dot[i][2] = rnd() - 16384;
                dot[i][3] = 0;
                if (frame > 1900 && !(frame & 31) && grav > 0) grav--;
            } else if (frame < 2400) {
                a = frame - 2360;
                for (b = 0; b < 132 * 3; b += 3) {
                    int v, m = 63 * SC(b);
                    v = pal[b] + a * 3 * SC(b); pal2[b] = v > m ? m : v;
                    v = pal[b + 1] + a * 3 * SC(b); pal2[b + 1] = v > m ? m : v;
                    v = pal[b + 2] + a * 4 * SC(b); pal2[b + 2] = v > m ? m : v;
                }
            } else if (frame < 2440) {
                a = 63 - (frame - 2400) * 2;
                if (a < 0) a = 0;
                memset(pal2, a, 96);
                memset(pal2 + 96, a * 4, sizeof(pal2) - 96);
            }
            if (dropper > 4000) dropper -= 100;
            rotcos = icos(rot) * 64;
            rotsin = isin(rot) * 64;
            rots += 2;
            if (frame > 1900) {
                rot += rota / 64;
                rota--;
            } else
                rot = isin(rots);
            f++;
            if (nph && grav != gravity) {
                /* the gravity changed with this phase: the steps so far
                 * with the old one first (none for the new ball) */
                spawn[i] = nph + 1;
                dots_phys(&dot[0][0], DOTN, spawn, nph, gravity, gravd);
                nph = 0;
                memset(spawn, 0, sizeof(spawn));
            }
            gravity = grav;
            spawn[i] = nph + 1;         /* first step of ball i */
            nph++;
        }
        if (nph) {
            dots_phys(&dot[0][0], DOTN, spawn, nph, gravity, gravd);
            memset(spawn, 0, sizeof(spawn));
        }
        dots_draw(&dot[0][0], &dot[DOTN][0], rotsin * 9 / 8, rotcos * 9 / 8, dtab[0], pat + 16,
                  row[cur], buf[cur]);
        k_set_copper(cop[cur]);
        k_waitvbl();
        /* clear the screen shown before (drawn into again in two frames) */
        b = cur ? cur - 1 : 2;
        k_wait_blitter();
        BLTCON0 = 0x0100;
        BLTCON1 = 0;
        BLTDPT = (u32)buf[b];
        BLTDMOD = 0;
        BLTSIZE = ((BUFSZ / 84) << 6) | 42;
        cur = cur == 2 ? 0 : cur + 1;
    }
    k_wait_blitter();
}
