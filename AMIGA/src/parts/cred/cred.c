/*
 * CRED - the credits: 21 screens, a picture of the part slides in from
 * the right and the names rise from below, stay, and leave
 * (CREDITS/MAIN.C).  Amiga layout: picture above, names below.  Nothing is
 * drawn while they move: the picture is in the middle of a wide buffer that
 * the hardware scrolls sideways, and the text rises because the copper
 * switches to its planes further up on every frame.
 */
#include "kernel.h"
#include "cred_data.h"

#define LINE0 0x48
#define PICY 6
#define PICB 102                /* picture buffer: bytes per row, */
#define PICX 336                /* the picture's place in it */
#define PICPL (PICB * 100)
#define TEXTY 114
#define LINEH 21
#define TEXTH (2 + 5 * LINEH)   /* (to line 221: PAL has room below the original's 200) */
#define BOTTOM (TEXTY + TEXTH)

static u8 *pbuf, *tbuf;
static u32 *cop[2];
static u16 *colp[2];
static u16 *picp[2], *textp[2];  /* what changes in the copper lists */

/* as the released demo shows them (the sources differ on a few screens); all
 * of them get this port's line as well */
static const char port[] = "AMIGA PORT - CLAUDE";
static const char *const texts[NPICS] = {
    "GRAPHICS - MARVEL\0MUSIC - SKAVEN\0CODE - WILDFIRE\0",
    "GRAPHICS - MARVEL\0MUSIC - SKAVEN\0CODE - PSI\0OBJECTS - WILDFIRE\0",
    "GRAPHICS - MARVEL\0MUSIC - SKAVEN\0CODE - WILDFIRE\0ANIMATION - TRUG\0",
    "\0GRAPHICS - PIXEL\0",
    "GRAPHICS - PIXEL\0MUSIC - PURPLE MOTION\0CODE - PSI\0",
    "\0MUSIC - PURPLE MOTION\0CODE - TRUG\0",
    "\0MUSIC - PURPLE MOTION\0CODE - PSI\0",
    "\0MUSIC - PURPLE MOTION\0CODE - PSI\0",
    "\0GRAPHICS - PIXEL\0MUSIC - PURPLE MOTION\0",
    "GRAPHICS - PIXEL\0MUSIC - PURPLE MOTION\0CODE - TRUG\0RENDERING - TRUG\0",
    "SKETCH - SKAVEN\0GRAPHICS - PIXEL\0MUSIC - PURPLE MOTION\0CODE - PSI\0",
    "SKETCH - SKAVEN\0GRAPHICS - PIXEL\0MUSIC - PURPLE MOTION\0CODE - PSI\0",
    "\0MUSIC - PURPLE MOTION\0CODE - WILDFIRE\0",
    "\0MUSIC - PURPLE MOTION\0CODE - WILDFIRE\0",
    "\0MUSIC - PURPLE MOTION\0CODE - PSI\0",
    "GRAPHICS - PIXEL\0MUSIC - PURPLE MOTION\0CODE - TRUG\0RENDERING - TRUG\0",
    "\0MUSIC - PURPLE MOTION\0CODE - PSI\0",
    "GRAPHICS - MARVEL\0MUSIC - PURPLE MOTION\0CODE - PSI\0",
    "MUSIC - SKAVEN\0CODE - PSI\0WORLD - TRUG\0",
    "\0GRAPHICS - PIXEL\0MUSIC - PURPLE MOTION\0",
    "GRAPHICS - PIXEL\0MUSIC - SKAVEN\0CODE - WILDFIRE\0",
};

/* text into tbuf (4 planes of 40 x TEXTH), centred, grey levels 1..9 */
static const char *print_line(int y, const char *t)
{
    int w = 0, x, k, r;
    const char *p;
    for (p = t; *p; p++)
        w += cfontab[(*p & 127) * 2 + 1] + 2;
    x = 160 - w / 2;
    for (p = t; *p; p++) {
        int sx = cfontab[(*p & 127) * 2], cw = cfontab[(*p & 127) * 2 + 1];
        for (k = 0; k < cw; k++, x++) {
            if (x < 0 || x >= 320) continue;
            for (r = 0; r < 16; r++) {
                int v = cfont[r * 1500 + sx + k], pl;
                if (!v) continue;
                for (pl = 0; pl < 4; pl++)
                    if (v & (1 << pl))
                        tbuf[pl * 40 * TEXTH + (y + r) * 40 + (x >> 3)] |= 0x80 >> (x & 7);
            }
        }
        x += 2;
    }
    return p + 1;
}

/* the picture's left edge at screen x (-160..320), the text dy rows lower */
static void show(int b, int x, int dy)
{
    int left = PICX - x, i;
    u32 a = (u32)pbuf + ((left + 15) >> 4) * 2 - 2;
    u16 *c = picp[b];
    c[1] = (-left & 15) * 0x11;
    for (i = 0; i < 5; i++, a += PICPL) {
        c[3 + i * 4] = a >> 16;
        c[5 + i * 4] = a;
    }
    i = LINE0 + TEXTY + dy;
    /* (at least two lines above the end, and never in line 255, after which
     * the copper waits for line 256) */
    if (i == 255) i = 254;
    c = textp[b];
    if (i < 256) {
        c[0] = i << 8 | 0x07;
        c[1] = 0xfffe;
        c[3] = 0x4200;
        c[4] = 0xffdf;
        c[5] = 0xfffe;
        c[7] = 0x4200;
    } else {
        c[0] = 0xffdf;
        c[1] = 0xfffe;
        c[3] = 0x0200;
        c[4] = (i & 0xff) << 8 | 0x07;
        c[5] = 0xfffe;
        c[7] = i < LINE0 + BOTTOM ? 0x4200 : 0x0200;
    }
    k_set_copper(cop[b]);
    k_waitvbl();
}

static void set_pic(int pic)
{
    const u32 *src = (const u32 *)(cpics + pic * 8000);
    int p, y;
    for (p = 0; p < 4; p++) {
        u8 *d = pbuf + p * PICPL + PICX / 8;
        for (y = 0; y < 100; y++, d += PICB) {
            u16 *q = (u16 *)d;
            const u16 *f = (const u16 *)src;
            int k;
            for (k = 0; k < 10; k++) q[k] = f[k];
            src += 5;
        }
    }
}

static void set_pal(int pic)
{
    int i, b;
    for (b = 0; b < 2; b++) {
        colp[b][1] = 0;
        for (i = 1; i < 16; i++) {
            int g = i < 10 ? 7 * i : 63;
            colp[b][i * 2 + 1] = (g >> 2) * 0x111;
        }
        for (i = 0; i < 16; i++) {
            const u8 *c = cpals + (pic * 16 + i) * 3;
            colp[b][(16 + i) * 2 + 1] = ((c[0] >> 2) << 8) | ((c[1] >> 2) << 4) | (c[2] >> 2);
        }
    }
}

/* the way of the text for y = 0..200 * 128 (all of it) */
#define RISE(y) ((y) / 256 + (y) / 2800)

void part_main(void)
{
    u32 *c;
    int i, b = 0, pic;
    pbuf = k_alloc(PICPL * 5);
    tbuf = k_alloc(40 * TEXTH * 4);
    for (i = 0; i < 100; i++)           /* plane 4: colours 16..31 */
        memset(pbuf + 4 * PICPL + i * PICB + PICX / 8, 0xff, 20);
    for (i = 0; i < 2; i++) {
        c = cop[i] = k_alloc(80 * 4);
        *c++ = CMOVE(R_DIWSTRT, 0x2c81);
        *c++ = CMOVE(R_DIWSTOP, 0x2cc1);
        *c++ = CMOVE(R_DDFSTRT, 0x0030);
        *c++ = CMOVE(R_DDFSTOP, 0x00d0);
        *c++ = CMOVE(R_BPL1MOD, PICB - 42);
        *c++ = CMOVE(R_BPL2MOD, PICB - 42);
        *c++ = CMOVE(R_BPLCON2, 0);
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        colp[i] = (u16 *)c;
        for (pic = 0; pic < 32; pic++)
            *c++ = CMOVE(R_COLOR00 + pic * 2, 0);
        picp[i] = (u16 *)c;
        *c++ = CMOVE(R_BPLCON1, 0);
        for (pic = 0; pic < 10; pic++)
            *c++ = CMOVE(R_BPL1PTH + pic * 2, 0);
        *c++ = CWAIT(LINE0 + PICY, 0x07);
        *c++ = CMOVE(R_BPLCON0, 0x5200);
        *c++ = CWAIT(LINE0 + PICY + 100, 0x07);
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        *c++ = CWAIT(LINE0 + PICY + 101, 0x07);
        *c++ = CMOVE(R_DDFSTRT, 0x0038);
        *c++ = CMOVE(R_BPLCON1, 0);
        *c++ = CMOVE(R_BPL1MOD, 0);
        *c++ = CMOVE(R_BPL2MOD, 0);
        for (pic = 0; pic < 4; pic++) {
            u32 a = (u32)tbuf + pic * 40 * TEXTH;
            *c++ = CMOVE(R_BPL1PTH + pic * 4, a >> 16);
            *c++ = CMOVE(R_BPL1PTH + pic * 4 + 2, a & 0xffff);
        }
        textp[i] = (u16 *)c;            /* see show() */
        *c++ = CWAIT_PAL;
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        *c++ = CWAIT_PAL;
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        *c++ = CWAIT((LINE0 + BOTTOM) & 0xff, 0x07);
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        *c++ = CEND;
    }
    for (pic = 0; pic < NPICS && !k_exit(); pic++) {
        const char *t = texts[pic];
        int y, v, line = 0;
        u32 t0, ph;
        memset(tbuf, 0, 40 * TEXTH * 4);
        /* like prtc(): a leading empty string leaves the first line empty */
        for (;;) {
            t = print_line(line * LINEH, t);
            line++;
            if (!*t || line >= 4) break;
        }
        print_line(line * LINEH, port);
        set_pic(pic);
        set_pal(pic);
        /* slide in: y *= 12/13 per VGA frame */
        y = 200 * 128;
        t0 = k_frames;
        ph = 0;
        while (y > 0 && !k_exit()) {
            u32 now = (k_frames - t0) * 7 / 5;
            while (ph < now && y > 0) {
                y = (s32)y * 12 / 13;
                ph++;
            }
            show(b, 80 + y / 80, RISE(y));
            b ^= 1;
        }
        show(b, 80, 0);
        b ^= 1;
        /* stay for 200 VGA frames */
        t0 = k_frames;
        while (!k_exit() && (k_frames - t0) * 7 / 5 < 200)
            k_waitvbl();
        /* leave: accelerating */
        y = 0;
        v = 0;
        t0 = k_frames;
        ph = 0;
        while (y < 200 * 128 && !k_exit()) {
            u32 now = (k_frames - t0) * 7 / 5;
            while (ph < now && y < 200 * 128) {
                y += v;
                v += 15;
                ph++;
            }
            if (y > 200 * 128) y = 200 * 128;
            show(b, 80 - y / 80, RISE(y));
            b ^= 1;
        }
    }
}
