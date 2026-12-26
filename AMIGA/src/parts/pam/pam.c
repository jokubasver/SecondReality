/*
 * PAM - the planet explosion (original PAM/OUTTAA.C, Wildfire).
 * 39 pictures (from PRAX4.FLI) over the horizon, with white flashes done
 * by fading the palette towards white.
 *
 * Each picture is the rectangle that differs from the background, in 4
 * bitplanes with 15 colours of its own (0 = the background shows).  They
 * are unpacked while U2A's last picture, the empty horizon, is still
 * there; the vertical blank puts them over the background with the blitter,
 * so that the steps come in time even when the unpacking is not done.
 * Plane 5 is the mask.
 *
 * There is no room for all of them at once: the first ones, which are
 * small, lie where the last one goes when they have been shown.
 */
#include "kernel.h"
#include "pam_data.h"

#define H 200
#define PL (40 * H)
#define LINE0 0x48
#define N 39                                /* (the 40th would be in time for almost pure white) */
#define STEPS 45

extern volatile u8 k_mixing;

static u8 *buf[2];
static u8 *bg, *pic[N];
static u32 *cop[2];
static u16 *colp[2];
static volatile int decoded, step, busy;
static int cur;
static u32 t0;

/* how white it is at each step */
static const u8 wfade[STEPS + 1] = {
    63, 32, 16, 8, 4, 2, 1, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    1, 2, 4, 6, 9, 14, 20, 28, 37, 46,
    56, 63, 63, 63, 63, 63
};
static const u8 white[48] = {
    63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,
    63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63 };

/* picture 0 .. N - 1 (-1 = none), level 0 = as it is .. 63 = white */
static void set_colours(int b, int k, int level)
{
    u16 c[32], *d = colp[b] + 1;
    int i;
    k_fade_pal(pam_pal, white, c, 16, level);
    if (k >= 0)
        k_fade_pal(pam_pals + k * 48, white, c + 16, 16, level);
    else
        for (i = 16; i < 32; i++) c[i] = c[0];
    for (i = 0; i < 32; i++, d += 2)
        *d = c[i];
}

static void build_copper(int b)
{
    u32 *c = cop[b];
    int i;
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
        u32 a = (u32)buf[b] + i * PL;
        *c++ = CMOVE(R_BPL1PTH + i * 4, a >> 16);
        *c++ = CMOVE(R_BPL1PTH + i * 4 + 2, a & 0xffff);
    }
    *c++ = CWAIT(LINE0, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x5200);
    *c++ = CWAIT_PAL;
    *c++ = CWAIT((LINE0 + H) & 0xff, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *c++ = CEND;
}

/* Puts picture k over the background.  It covers all of the one before. */
static void compose(int b, int k)
{
    const u16 *ix = pam_index + k * 8;
    const u8 *s = pic[k];
    int n = ix[5], w = ix[7], p;
    u16 size = (n << 6) | w, mod = 40 - 2 * w;
    u32 pl = (u32)n * w * 2, off = ix[4] * 40 + ix[6] * 2;
    u8 *mask = buf[b] + 4 * PL + off;
    /* mask = p0 | p1 | p2 | p3 */
    k_wait_blitter();
    BLTAFWM = BLTALWM = 0xffff;
    BLTCON0 = 0x0ffe;
    BLTCON1 = 0;
    BLTAMOD = BLTBMOD = BLTCMOD = 0;
    BLTDMOD = mod;
    BLTAPT = (u32)s;
    BLTBPT = (u32)(s + pl);
    BLTCPT = (u32)(s + 2 * pl);
    BLTDPT = (u32)mask;
    BLTSIZE = size;
    k_wait_blitter();
    BLTCON0 = 0x0dfc;                       /* A | B */
    BLTAMOD = 0;
    BLTBMOD = mod;
    BLTAPT = (u32)(s + 3 * pl);
    BLTBPT = (u32)mask;
    BLTDPT = (u32)mask;
    BLTSIZE = size;
    /* planes: explosion | (background & ~mask) */
    for (p = 0; p < 4; p++) {
        k_wait_blitter();
        BLTCON0 = 0x0ff4;
        BLTCMOD = mod;
        BLTAPT = (u32)(s + p * pl);
        BLTBPT = (u32)(bg + p * PL + off);
        BLTCPT = (u32)mask;
        BLTDPT = (u32)(buf[b] + p * PL + off);
        BLTSIZE = size;
    }
    k_wait_blitter();
}

/* a new step every 4 VGA frames */
static void vbl(void)
{
    int f, b;
    if (busy || k_mixing || step >= STEPS)
        return;
    f = (k_frames - t0) * 70 / (50 * 4) + 1;
    if (f <= step)
        return;
    busy = 1;
    if (f > step + 1)
        f = step + 1;                       /* late: none is left out */
    b = cur ^ 1;
    k_set_ipl(1);                           /* (the music goes on) */
    if (f <= N) {
        if (f > decoded) {
            busy = 0;                       /* not unpacked yet */
            return;
        }
        if (pic[f - 1])
            compose(b, f - 1);
    }
    set_colours(b, f <= N ? f - 1 : N - 1, wfade[f]);
    k_set_copper(cop[b]);
    cur = b;
    step = f;
    busy = 0;
}

static u32 size(int k)
{
    const u16 *ix = pam_index + k * 8;
    return (u32)ix[5] * ix[7] * 8 + 32;     /* (the unpacker may write a little more) */
}

static int first;                           /* the first picture with its own place */

/* a place for every picture, the large ones first */
static void places(void)
{
    u32 at = 0, last = size(N - 1);
    int k;
    pic[N - 1] = k_alloc(last);
    for (k = 0; at + size(k) <= last; k++) {
        pic[k] = pic[N - 1] + at;
        at += size(k);
    }
    first = k;
    for (k = N - 2; k >= first; k--)
        pic[k] = k_mem_free_largest() >= size(k) ? k_alloc(size(k)) : 0;
}

/* returns 0 if there is nothing to do */
static int unpack_next(void)
{
    const u16 *ix = pam_index + decoded * 8;
    if (decoded == N || (decoded == N - 1 && step <= first))
        return 0;
    if (pic[decoded])
        k_unpack(pam_packed + (((u32)ix[0] << 16) | ix[1]), pic[decoded]);
    decoded++;
    return 1;
}

void part_main(void)
{
    int p, b;
    bg = k_alloc(PL * 4 + 64);
    k_unpack(pam_bg, bg);
    for (b = 0; b < 2; b++) {
        buf[b] = k_alloc(PL * 5);
        cop[b] = k_alloc(60 * 4);
        for (p = 0; p < 4; p++)
            k_blit_copy(bg + p * PL, 0, buf[b] + p * PL, 0, 20, H, 0);
        build_copper(b);
        set_colours(b, -1, 0);
    }
    k_wait_blitter();
    k_set_copper(cop[0]);
    places();

    while (k_mus_sync() < 10 && !k_exit()) {
        if (!unpack_next())
            k_waitvbl();
    }
    t0 = k_frames;
    k_vbl_hook = vbl;
    while (!k_exit() && step < STEPS) {
        if (!unpack_next())
            k_waitvbl();
    }
    k_vbl_hook = NULL;
    /* end on white */
    {
        static u32 end[4] CHIPDATA = { CMOVE(R_BPLCON0, 0x0200), CMOVE(R_COLOR00, 0xfff), CEND, CEND };
        k_set_copper(end);
    }
}
