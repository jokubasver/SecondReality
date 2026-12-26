/*
 * U2E - second vector part: the flight through the city (VISU/C/U2E.C),
 * played by the vector animation player.  Starts from white: the letterbox
 * bars fade to black while the window stays white, then the city is drawn
 * once the music passes order 18; at the end the screen fades to white.
 */
#include "../../common/vecplay.h"
#include "u2e_anim.h"

#define H 150
#define PLANES 5
#define COLOURS (1 << PLANES)
#define LINE0 0x48
#define TOP (LINE0 + 25)

static u16 *colp[3];
static u16 last_pal[COLOURS];

static void build_copper(int b)
{
    u32 *c = va_cop[b];
    int i;
    *c++ = CMOVE(R_DIWSTRT, 0x2c81);
    *c++ = CMOVE(R_DIWSTOP, 0x2cc1);
    *c++ = CMOVE(R_DDFSTRT, 0x0038);
    *c++ = CMOVE(R_DDFSTOP, 0x00d0);
    *c++ = CMOVE(R_BPL1MOD, 40 * PLANES - 40);
    *c++ = CMOVE(R_BPL2MOD, 40 * PLANES - 40);
    *c++ = CMOVE(R_BPLCON1, 0);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    for (i = 0; i < PLANES; i++) {
        u32 a = (u32)va_buf[b] + i * 40;
        *c++ = CMOVE(R_BPL1PTH + i * 4, a >> 16);
        *c++ = CMOVE(R_BPL1PTH + i * 4 + 2, a & 0xffff);
    }
    colp[b] = (u16 *)c;
    for (i = 0; i < COLOURS; i++)
        *c++ = CMOVE(R_COLOR00 + i * 2, 0xfff);
    *c++ = CWAIT(TOP, 0x07);
    *c++ = CMOVE(R_BPLCON0, PLANES << 12 | 0x200);
    *c++ = CWAIT(TOP + H, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *c++ = CEND;
}

static void colours(int b, const u16 *pal)
{
    u16 *c = colp[b] + 1;
    int i;
    for (i = 0; i < COLOURS; i++, c += 2)
        *c = last_pal[i] = pal[i];
}

/* level 0 = palette .. 64 = white */
static void to_white(int white)
{
    int i, b;
    for (i = 0; i < COLOURS; i++) {
        u16 c = last_pal[i];
        int r = (c >> 8) & 15, g = (c >> 4) & 15, bl = c & 15;
        r += ((15 - r) * white) >> 6;
        g += ((15 - g) * white) >> 6;
        bl += ((15 - bl) * white) >> 6;
        for (b = 0; b < 3; b++)
            colp[b][i * 2 + 1] = (r << 8) | (g << 4) | bl;
    }
}

void part_main(void)
{
    static const struct va_anim anim = {
        u2e_head, u2e_bits, u2e_tab, U2E_KEYS, PLANES, H
    };
    u32 *lb, *c, t0;
    int i;
    for (i = 0; i < 3; i++) {
        va_buf[i] = k_alloc(40 * PLANES * H);
        va_cop[i] = k_alloc((8 + 2 * PLANES + COLOURS + 5) * 4);
        build_copper(i);
    }
    va_colours = colours;

    /* white screen, then the letterbox bars fade to black (the window
     * stays white): COLOR00 per region */
    lb = k_alloc(16 * 4);
    c = lb;
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *c++ = CMOVE(R_COLOR00, 0xfff);
    *c++ = CWAIT(TOP, 0x07);
    *c++ = CMOVE(R_COLOR00, 0xfff);
    *c++ = CWAIT(TOP + H, 0x07);
    *c++ = CMOVE(R_COLOR00, 0xfff);
    *c++ = CEND;
    k_set_copper(lb);
    t0 = k_frames;
    while (!k_exit()) {
        int f = (k_frames - t0) * 7 / 5, l;
        u16 v;
        if (f >= 32 + 33) break;
        l = f < 32 ? 63 : 63 - (f - 32) * 2;
        if (l < 0) l = 0;
        v = (l >> 2) * 0x111;
        lb[1] = CMOVE(R_COLOR00, v);
        lb[5] = CMOVE(R_COLOR00, v);
        k_waitvbl();
    }
    lb[1] = CMOVE(R_COLOR00, 0);
    lb[5] = CMOVE(R_COLOR00, 0);
    /* the city starts after order 18 */
    while (!k_exit() && k_mus_order <= 18)
        k_waitvbl();

    va_init(&anim);
    while (!k_exit() && va_frame())
        ;
    va_end();

    /* fade to white */
    t0 = k_frames;
    for (;;) {
        int f = (k_frames - t0) * 7 / 5;
        if (f >= 16 || k_exit()) break;
        to_white(f * 4 + 4);
        k_waitvbl();
    }
    to_white(64);
    k_waitvbl();
}
