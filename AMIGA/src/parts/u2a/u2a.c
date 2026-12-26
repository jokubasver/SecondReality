/*
 * U2A - first vector part: the mothership and fighters over the horizon.
 * Original: VISU/C/U2A.C (Psi).
 *
 * The ships are playfield 1 (3 planes): outlines from the vector animation
 * player as long as they are big, then one small picture per screen refresh.
 * The horizon is playfield 2 (3 planes); its colours change from line to
 * line.
 */
#include "../../common/vecplay.h"
#include "u2a_anim.h"
#include "u2a_bg.h"

#define H 150
#define LINE0 0x61
#define STRIDE (40 * 3)

static u16 *colp[3];
static u32 *cop_bg;                         /* the background's colours */
static u8 *bg;                              /* its planes */

static void build_background(void)
{
    const u16 *q = bg_change;
    u32 *c;
    int i, y = -1;
    cop_bg = c = k_alloc((BG_CHANGES + H + 6) * 4);
    for (i = 0; i < BG_CHANGES; i++, q += 3) {
        if (q[0] > 0 && y <= 0) {
            *c++ = CWAIT(LINE0, 0x07);
            *c++ = CMOVE(R_BPLCON0, 0x6600);    /* two playfields */
        }
        if (q[0] != y) {
            y = q[0];
            if (y)
                *c++ = CWAIT(LINE0 + y - 1, 0xdf);
        }
        *c++ = CMOVE(R_COLOR00 + 16 + q[1] * 2, q[2]);
    }
    *c++ = CWAIT(LINE0 + H, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *c++ = CEND;
}

static void build_copper(int b)
{
    u32 *c = va_cop[b];
    int i;
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *c++ = CMOVE(R_DIWSTRT, 0x2c81);
    *c++ = CMOVE(R_DIWSTOP, 0x2cc1);
    *c++ = CMOVE(R_DDFSTRT, 0x0038);
    *c++ = CMOVE(R_DDFSTOP, 0x00d0);
    *c++ = CMOVE(R_BPL1MOD, STRIDE - 40);
    *c++ = CMOVE(R_BPL2MOD, STRIDE - 40);
    *c++ = CMOVE(R_BPLCON1, 0);
    *c++ = CMOVE(R_BPLCON2, 0);
    for (i = 0; i < 3; i++) {
        u32 a = (u32)va_buf[b] + i * 40, g = (u32)bg + i * 40;
        *c++ = CMOVE(R_BPL1PTH + i * 8, a >> 16);
        *c++ = CMOVE(R_BPL1PTH + i * 8 + 2, a & 0xffff);
        *c++ = CMOVE(R_BPL1PTH + i * 8 + 4, g >> 16);
        *c++ = CMOVE(R_BPL1PTH + i * 8 + 6, g & 0xffff);
    }
    *c++ = CMOVE(R_COLOR00, 0);
    colp[b] = (u16 *)c + 1;
    for (i = 1; i < 8; i++)
        *c++ = CMOVE(R_COLOR00 + i * 2, 0);
    *c++ = CMOVE(R_COP2LCH, (u32)cop_bg >> 16);
    *c++ = CMOVE(R_COP2LCH + 2, (u32)cop_bg & 0xffff);
    *c++ = CMOVE(R_COPJMP2, 0);
    *c++ = CEND;
}

static void colours(int b, const u16 *pal)
{
    u16 *c = colp[b];
    int i;
    for (i = 1; i < 8; i++, c += 2)
        *c = pal[i];
}

static int over(void)
{
    return k_exit() || (k_mus_order > 11 && k_mus_row > 54) || k_mus_order > 12;
}

/* the end of the flight: small pictures */
static void small_ships(void)
{
    const u8 *r = small_rect;
    const u16 *d = (const u16 *)small_data;
    int n = 0;
    while (!over()) {
        int f = va_next() - SMALL_FIRST, b, w, h, x;
        u16 *s;
        if (f < 0) f = 0;
        if (f >= SMALL_N)
            break;
        for (; n < f; n++, r += 4)
            d += r[1] * r[3] * 3;
        b = va_picture(r[0], r[1], r[2], r[3]);
        /* the palettes follow the flight */
        for (x = 0; f >= SMALL_N * (x + 1) / SMALL_PARTS; x++)
            ;
        va_colours(b, small_pal + x * 8);
        w = r[1];
        s = (u16 *)(va_buf[b] + mulu16(r[2], STRIDE) + r[0] * 2);
        for (h = r[3] * 3; h--; s += 20 - w)
            for (x = w; x--; )
                *s++ = *d++;
        n++;
        r += 4;
        va_ready();
    }
}

void part_main(void)
{
    static const struct va_anim anim = {
        u2a_pal, u2a_pts, u2a_edges, u2a_moves, U2A_KEYS, U2A_DURATIONS, 3, H
    };
    int i;
    /* (a copy: it stays on the screen while the next part is loaded over
     * this one) */
    bg = k_alloc(STRIDE * H);
    memcpy(bg, bg_planes, STRIDE * H);
    build_background();
    for (i = 0; i < 3; i++) {
        va_buf[i] = k_alloc(STRIDE * H);
        va_cop[i] = k_alloc(40 * 4);
        build_copper(i);
    }
    va_colours = colours;

    /* original starts at order 10 row 47 */
    while (!k_exit() && !(k_mus_order > 10 && k_mus_row > 46) && k_mus_order < 12)
        k_waitvbl();
    va_init(&anim);
    while (!over()) {
        if (!va_frame()) {
            small_ships();
            break;
        }
    }
    va_end();
}
