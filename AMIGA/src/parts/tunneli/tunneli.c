/*
 * TUNNELI - the dot tunnel (TUNNELI/TUN10.PAS, Trug).
 * 77 rings of 64 dots move towards the viewer along a wavy path; the
 * brightness falls off with depth and the rings alternate between two
 * brightness groups.
 *
 * Amiga version: that is up to 4500 dots in a frame, so there is code made
 * for each size of ring and each position in a byte: a bset per dot (see
 * plot.S).  The planes have room above and below the screen, so the dots
 * there need no checks.  The code is made while the first rings are still
 * far away, so the tunnel starts at once.
 */
#include "kernel.h"
#include "tunneli_data.h"

#define H 200
#define ABOVE 116                   /* rows the rings reach over the top .. */
#define BELOW 49                    /* .. and the bottom */
#define PLANE ((ABOVE + H) * 40)    /* from plane to plane (plot.S) */
#define BUFSZ (3 * PLANE + BELOW * 40)
#define LINE0 0x48
#define PAIRS 33                    /* dots of a ring: pairs above each other */
#define CODE (33 * 8 + 4)           /* code for a ring at one x & 7 */
#define SLOTS 77

struct slot { u8 *code; s16 left, right; const s16 *xs; u16 mask[2]; };
void tun_draw(const s16 *ring, const struct slot *s, int n, const s16 *mid, u8 *buf, const s16 *mul40);
void tun_code(u8 *code, const s16 *xs, const u8 *v);

static struct slot slot[SLOTS];     /* from far to near */
static s16 mul40[2 * 256];
static u8 *buf[3];                  /* triple: the blitter clears one */
static u32 *cop[3];

static u8 *code;
static int made;                    /* circles that have their code */

static void make_one(void)
{
    tun_code(code + made * 8 * CODE, px + made * PAIRS, pv + made * PAIRS);
    k_flush_cache();
    made++;
}

static u32 clear_at;                /* the next plane to clear .. */
static volatile int clear_n;        /* .. and how many */

/* clears the planes one after the other (blitter interrupt) */
static void clear_next(void)
{
    if (!clear_n)
        return;
    while (!k_blit_ended())             /* (nothing else uses the blitter) */
        ;
    clear_n--;
    BLTDPT = clear_at;
    clear_at += PLANE;
    BLTSIZE = H << 6 | 20;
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
    for (i = 0; i < 8; i++)
        *c++ = CMOVE(R_COLOR00 + i * 2, greys[i] * 0x111);
    for (i = 0; i < 3; i++) {
        u32 a = (u32)buf[b] + i * PLANE + ABOVE * 40;
        *c++ = CMOVE(R_BPL1PTH + i * 4, a >> 16);
        *c++ = CMOVE(R_BPL1PTH + i * 4 + 2, a & 0xffff);
    }
    *c++ = CWAIT(LINE0, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x3200);
    *c++ = CWAIT_PAL;
    *c++ = CWAIT((LINE0 + H) & 0xff, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *c++ = CEND;
}

void part_main(void)
{
    int i, cur = 0;
    u32 start;
    code = k_alloc_raw(CIRCLES * 8 * CODE);
    for (i = 0; i < SLOTS; i++) {
        struct slot *s = &slot[i];
        s->code = code + circle[i] * 8 * CODE;
        s->xs = px + circle[i] * PAIRS;
        s->left = -s->xs[0];
        s->right = 319 - s->xs[PAIRS - 1];
        s->mask[0] = shade[i * 2];
        s->mask[1] = shade[i * 2 + 1];
    }
    for (i = -256; i < 256; i++)
        mul40[256 + i] = i * 40;
    for (i = 0; i < 3; i++) {
        int p;
        buf[i] = k_alloc_raw(BUFSZ);
        for (p = 0; p < 3; p++)
            k_blit_clear(buf[i] + p * PLANE + ABOVE * 40, 0, 20, H);
        cop[i] = k_alloc(32 * 4);
        build_copper(i);
    }
    k_blit_hook = clear_next;
    INTREQ = INTF_BLIT;
    INTENA = INTF_SETCLR | INTF_BLIT;
    k_set_copper(cop[0]);
    start = k_frames - 12;              /* (17 steps without a ring yet) */
    for (;;) {
        /* one ring per 70 Hz frame */
        int n = (k_frames - start) * 7 / 5;
        const s16 *p;
        if (n > VEKE || k_exit())
            break;
        /* draw into the buffer the blitter cleared meanwhile, then start
         * clearing the one shown until now */
        cur = cur == 2 ? 0 : cur + 1;
        p = path + n * 3;
        /* the first ring is in slot n - 20 */
        if (n >= 20)
            while (made < CIRCLES && made <= circle[n < 20 + SLOTS ? n - 20 : SLOTS - 1])
                make_one();
        tun_draw(p + 80 * 3, slot, SLOTS, p + 5 * 3, buf[cur] + (ABOVE + 100) * 40, mul40 + 256);
        k_set_copper(cop[cur]);
        {
            u32 f = k_frames;
            while (made < CIRCLES && k_frames == f && BEAMLINE < 170)
                make_one();
        }
        k_waitvbl();
        while (clear_n)                 /* (long done) */
            ;
        k_wait_blitter();
        clear_at = (u32)buf[cur ? cur - 1 : 2] + ABOVE * 40;
        BLTCON0 = 0x0100;
        BLTCON1 = 0;
        BLTDMOD = 0;
        k_set_ipl(3);
        INTREQ = INTF_BLIT;
        clear_n = 3;
        clear_next();
        k_set_ipl(0);
    }
    while (clear_n)
        ;
    INTENA = INTF_BLIT;
    k_blit_hook = 0;
    k_wait_blitter();
    k_set_copper(k_empty_copper);
    k_waitvbl();
}
