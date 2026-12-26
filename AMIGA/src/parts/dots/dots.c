/*
 * MINVBALL - balls fountaining and bouncing on a floor (DOTS/MAIN.C, ASM.ASM).
 *
 * Amiga version: 4 interleaved bitplanes; plane 0 holds the ball centres
 * and the shadows, planes 1-3 the depth shade of the ball, so a ball costs
 * a few ORs.  A ball stays at the same distance from the middle while the
 * scene turns, so its column and depth come from a table by distance and
 * angle, without a multiplication (see draw.S); its height comes from a
 * table of paths until the gravity changes.  The floor gradient is colours 0
 * and 16 changed by the copper: two neighbouring greys, mixed by a grain that
 * is always in a fifth bitplane below.  Triple buffered: the blitter clears the
 * last shown screen while the CPU draws the next.  The physics runs at the
 * original 70 Hz.
 */
#include "kernel.h"
#include "dots_data.h"

#define DOTN 512
#define LINE0 0x48
#define ROW 168                 /* 4 planes x 42 bytes */
#define NROWS 205               /* the last 3 for balls off the screen */
#define BUFSZ (ROW * NROWS)
#define LEVELS (FINE + COARSE)
#define DEPTHS 600
#define CHANGE 1920             /* frame of the first change of gravity */

struct ball {
    const u32 *turn;
    u16 angle;
    union { struct { s16 yadd, y; } m; const s16 *path; } u;
};
struct dots {
    s16 row[768];
    u16 x[322][8];
    s16 depth[DEPTHS + 1][4];
};
void dots_run(struct ball *b, const struct dots *t, u8 *buf, int rot, int n, int gravity, int gravd);
void dots_path(s16 *path, int n, int y, int yadd, int gravity, int gravd);
void dots_turn(u32 *to, int down, int s, int c, int first, int n, int step, const s16 *inv);

static struct ball ball[DOTN + 1];     /* the last one ends the drawing loop */
static u32 lastturn[512];
static struct dots tab;
static s16 inv[DEPTHS];
static u8 *buf[3];
static u32 *cop[3];
static u16 *colp[3], *floorp[3];
static u8 *grainp;                      /* the fifth plane, a line every ROW bytes */
/* 0..15 colours (6 bit), 16..115 floor lines (6 bit * 4) */
#define NC 16
/* where the copper waits to change colour 0 at the picture's sides */
#define HLEFT 0x3c
#define HRIGHT 0xde
#define NPAL (NC + 100)
static u8 pal[NPAL * 3];
#define SC(a) ((a) < NC * 3 ? 1 : 4)
/* colour code of each depth shade: the frequent ones need few planes */
static const u8 code[7] = {1, 4, 2, 7, 3, 5, 6};

static int isin(int d) { return dsin[d & 1023]; }

static void make_tables(void)
{
    int a, i;
    for (a = 0; a < 768; a++) {
        int y = a - 512 + 100;
        tab.row[a] = (y < 0 || y > 199 ? 202 : y) * ROW - 32768;
    }
    for (i = 0; i <= 316; i++) {
        u16 *x = tab.x[i];
        a = i & 15;
        x[0] = (i >> 4) * 2;
        if (a <= 12) {
            x[2] = 0xc000 >> a;
            x[3] = 0x6000 >> a;
            x[4] = 0xf000 >> a;
        } else {
            u32 *l = (u32 *)(x + 2);
            x[1] = 1024;
            l[0] = 0xc0000000u >> a;
            l[1] = 0x60000000u >> a;
            l[2] = 0xf0000000u >> a;
        }
    }
    tab.x[321][1] = 2048;
    for (i = 0; i < 512; i++)
        lastturn[i] = DEPTHS * 8 << 16 | 321 * 16;       /* (its depth: all 0) */
    ball[DOTN].turn = lastturn;
    ball[DOTN].u.path = tab.row;
    for (i = 0; i < DEPTHS; i++) {
        int d = i * 32 + 16, bp = d * 8 / 9, v = (1 << 22) / bp, sh = 100 + (v >> 3);
        int cc = 15 - (((bp >> 8) - (43 + 20) / 2) * 3 / 4 + 8);
        if (cc < 0) cc = 0;
        if (cc > 14) cc = 14;
        inv[i] = i < 40 ? 0 : 81 * 65536 / d;
        tab.depth[i][0] = v > 32767 ? 32767 : v;
        tab.depth[i][1] = (sh > 199 ? 202 : sh) * ROW - 32768;
        tab.depth[i][2] = sh > 199 ? 0 : code[cc * 7 / 15] * 128;
    }
}

static void setpal(const u8 *p)
{
    int i, b, k;
    u8 *g = grainp;
    for (i = 0; i < NC; i++) {
        u16 v = 0;
        for (k = 0; k < 3; k++)
            v = v << 4 | *p++ >> 2;
        for (b = 0; b < 3; b++) {
            u16 *c = colp[b] + i * 2 + 1;
            c[0] = v;
            if (i) c[NC * 2 - 2] = v;           /* on the grain */
        }
    }
    /* the floor: a grey and how much there is of the next one, in 16ths */
    for (i = 0; i < 100; i++, p += 3, g += ROW) {
        int t = *p - (*p >> 4);
        u16 v = (t >> 4) * 0x111, w = v < 0xfff ? v + 0x111 : v;
        u32 m = grain[(i & 31) * 16 + (t & 15)], *q = (u32 *)g;
        for (b = 0; b < 3; b++) {
            u16 *c = floorp[b] + i * 12;
            c[3] = w;
            c[7] = v;
        }
        if (*q != m)
            for (k = 0; k < 10; k++)
                *q++ = m;
    }
}

void part_main(void)
{
    static const u8 cols[4][3] = {{0, 0, 0}, {4, 25, 30}, {8, 40, 45}, {16, 55, 60}};
    u8 pal2[NPAL * 3];
    u32 *c, *turn;
    s16 *paths;
    int a, b, i, j = 0, frame = 0, cur = 0;
    int grav = 3, gravd = 13, rot = 0, rots = 0, rota = -64, shown = 0, turned = 0, pathed = 0, moving = 0, nph;
    u32 t0, ph;
    make_tables();
    /* palette: 1 shadow, 2c / 2c + 1 ball edge / centre of shade code c */
    for (a = 0; a < 7; a++)
        for (b = 2; b < 4; b++) {
            int cc = 104 + a * 19, n = 2 * code[a] + (b - 2);
            pal[n * 3] = cols[b][0];
            pal[n * 3 + 1] = cols[b][1] * cc / 256;
            pal[n * 3 + 2] = cols[b][2] * cc / 256;
        }
    for (a = 0; a < 100; a++) {
        int cc = 64 - 256 / (a + 4);
        cc = cc * cc / 64;
        pal[(NC + a) * 3] = pal[(NC + a) * 3 + 1] = pal[(NC + a) * 3 + 2] = cc;
    }
    pal[3] = pal[4] = pal[5] = pal[(NC + 23) * 3] / 4;     /* shadow: colour 87 */
    grainp = k_alloc(100 * ROW);
    /* screens */
    for (i = 0; i < 3; i++) {
        buf[i] = k_alloc(BUFSZ);
        cop[i] = k_alloc((82 + 100 * 6) * 4);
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
        for (j = 0; j < NC; j++)
            *c++ = CMOVE(R_COLOR00 + j * 2, 0);
        for (j = 1; j < NC; j++)
            *c++ = CMOVE(R_COLOR16 + j * 2, 0);
        for (j = 0; j < 5; j++) {
            u32 p = j < 4 ? (u32)buf[i] + j * 42 : (u32)grainp;
            *c++ = CMOVE(R_BPL1PTH + j * 4, p >> 16);
            *c++ = CMOVE(R_BPL1PTH + j * 4 + 2, p & 0xffff);
        }
        *c++ = CWAIT(LINE0, 0x07);
        *c++ = CMOVE(R_BPLCON0, 0x4200);
        *c++ = CWAIT(LINE0 + 99, 0xdf);
        *c++ = CMOVE(R_BPLCON0, 0x5200);
        floorp[i] = (u16 *)c;
        for (j = 0; j < 100; j++) {
            int l = LINE0 + 100 + j;
            /* line 256: it has just waited for the end of line 255 */
            *c++ = l == 256 ? CMOVE(0x1fe, 0) : CWAIT(l & 0xff, 0x07);
            *c++ = CMOVE(R_COLOR16, 0);
            *c++ = CWAIT(l & 0xff, HLEFT);      /* the border is black */
            *c++ = CMOVE(R_COLOR00, 0);
            *c++ = CWAIT(l & 0xff, HRIGHT);
            *c++ = CMOVE(R_COLOR00, 0);
        }
        /* (already past line 256: no PAL wrap wait here) */
        *c++ = CWAIT((LINE0 + 200) & 0xff, 0x07);
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        *c++ = CMOVE(R_COLOR00, 0);
        *c++ = CEND;
    }
    memset(pal2, 0, sizeof(pal2));
    setpal(pal2);
    k_set_copper(cop[0]);
    /* (now that the last part's memory is free) */
    turn = k_alloc(LEVELS * 512 * 4);
    paths = k_alloc(PATHS * DOTN * 2);
    for (a = 0; a < DOTN; a++) {
        ball[a].turn = turn;
        ball[a].angle = 0;
        ball[a].u.path = paths + (2 + (2560 - 22000 - YTOP) / YSTEP) * DOTN;
    }
    j = 0;
    /* fade in (65 steps of 2 VGA frames) */
    t0 = k_frames;
    for (;;) {
        int s = 64 - (int)((k_frames - t0) * 7 / 5) / 2;
        if (s < 0) s = 0;
        for (a = 0; a < NPAL * 3; a++)
            pal2[a] = pal[a] > s * SC(a) ? pal[a] - s * SC(a) : 0;
        setpal(pal2);
        /* meanwhile the tables, a few paths and angles at a time (half a
         * turn) */
        for (a = 0; pathed < PATHS && (a < 2 || !s); a++, pathed++)
            dots_path(paths + pathed * DOTN, DOTN, pathed == 0 ? 4000 : pathed == 1 ? 8000 : YTOP + (pathed - 2) * YSTEP,
                      pathed == 0 ? -260 : pathed == 1 ? -300 : 0, grav, gravd);
        for (a = 0; turned <= 256 && (a < 4 || !s); a++, turned++) {
            int si = k_sin(turned * 2), co = k_cos(turned * 2), down = (512 - turned) % 512 - turned;
            dots_turn(turn + turned, down, si, co, 0, FINE, STEP, inv);
            dots_turn(turn + FINE * 512 + turned, down, si, co, (FINE + 3) * STEP, COARSE, 4 * STEP, inv);
        }
        k_waitvbl();
        if (!s || k_exit()) break;
    }
    t0 = k_frames;
    ph = 0;
    while (!k_exit() && frame < 2450) {
        u32 now = (k_frames - t0) * 7 / 5;
        a = k_mus_plus();
        if (a > -4 && a < 0) break;
        if (!moving && frame + (int)(now - ph) >= CHANGE) {
            /* the gravity changes: from here on step by step.  The speed is
             * the way of the last step, or right after a bounce that of the
             * next one */
            moving = 1;
            for (a = 0; a < DOTN; a++) {
                const s16 *w = ball[a].u.path + ph;
                int y = w[0], v = w[0] - w[-1], u = w[1] - w[0] - grav;
                ball[a].u.m.y = y;
                ball[a].u.m.yadd = u < 0 && v >= 0 ? u : v;
            }
            if (j) ball[dottaul[j - 1]].u.m.yadd = grav;    /* just dropped */
        }
        /* the 70 Hz phases since the last update: the new balls */
        for (nph = 0; ph < now && nph < 64; nph++) {
            struct ball *q = &ball[dottaul[j]];
            if (++j >= DOTN) j = 0;
            ph++;
            frame++;
            if (frame < FRAMES) {
                const s16 *p = paths + drop_path[frame - 1] * DOTN;
                q->turn = turn + (drop_at[frame - 1] & ~511);
                q->angle = (drop_at[frame - 1] & 511) * 4;
                if (!moving)
                    q->u.path = p - ph;         /* (the first step now) */
                else {
                    q->u.m.y = p[0];
                    q->u.m.yadd = grav;
                    for (a = 0; a < nph; a++) {
                        /* it is about to be moved by nph steps too many */
                        q->u.m.y -= q->u.m.yadd;
                        q->u.m.yadd -= grav;
                    }
                    q->u.m.y -= q->u.m.yadd;
                    q->u.m.yadd -= grav;
                }
                if (frame > 1900 && !(frame & 31) && grav > 0) grav--;
            }
            shown = rot;
            rots += 2;
            if (frame > 1900) {
                rot += rota / 64;
                rota--;
            } else
                rot = isin(rots);
        }
        if (nph)
            dots_run(ball, &tab, buf[cur], (shown * 2) & 0x7fc, moving ? nph : 0, moving ? grav : ph, gravd);
        if (frame >= FRAMES) {
            /* flash to white, then to black */
            if (frame < 2400) {
                a = frame - FRAMES;
                for (b = 0; b < NPAL * 3; b++) {
                    int m = 63 * SC(b), v = pal[b] + a * (b % 3 == 2 ? 4 : 3) * SC(b);
                    pal2[b] = v > m ? m : v;
                }
            } else {
                a = 63 - (frame - 2400) * 2;
                if (a < 0) a = 0;
                memset(pal2, a, NC * 3);
                memset(pal2 + NC * 3, a * 4, sizeof(pal2) - NC * 3);
            }
            setpal(pal2);
        }
        k_set_copper(cop[cur]);
        k_waitvbl();
        /* clear the screen shown before (drawn into again in two frames) */
        b = cur ? cur - 1 : 2;
        k_wait_blitter();
        BLTCON0 = 0x0100;
        BLTCON1 = 0;
        BLTDPT = (u32)buf[b];
        BLTDMOD = 0;
        BLTSIZE = ((ROW * 202 / 84) << 6) | 42;
        cur = cur == 2 ? 0 : cur + 1;
    }
    k_wait_blitter();
}
