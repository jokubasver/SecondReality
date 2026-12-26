/*
 * GLENZ - translucent "glenz" vectors on a bouncing checkered plate.
 * Original: GLENZ/MAIN.C, ZOOMER.C, VEC.ASM (Psi).
 *
 *  1. zoomer2: the title picture is closed by black bars from top and bottom
 *     while fading to grey (done with the copper over BEGLOGO's picture).
 *  2. the plate drops in and bounces.
 *  3. glenz object A bounces on the plate (jello), later object B joins.
 *
 * The original XORs all faces into one byte per pixel: 1, 2, 4 for object B
 * and the back of A, 8 and up for A's front faces.
 *
 * Bitplanes: P0,P1 plate (later object B), P2 back faces (colour bit 2),
 * P3,P4 front face shade slot.  The blitter draws each edge into the planes
 * that change there and fills the areas between them, with three pictures
 * and a queue of blits (blitq.h).  The 32 colours are recomputed for each
 * picture like the original's additive palette.
 */
#include "kernel.h"
#include "../../common/blitq.h"
#include "../../common/valine.h"
#include "glenz_data.h"

#define W 320
#define H 200
#define BPR 40
#define PL (BPR * H)
#define STRIDE (5 * BPR)                /* interleaved */
#define MIDDLE (H / 2 * STRIDE)
#define LINE0 0x48

static struct {
    u8 *buf;
    u32 *cop;
    u16 *col;
    struct rect used[5];                /* what the planes have to be cleared of */
    struct blit fill[5], clear[5], ready;
} scr[3];

/* ---------------------------------------------------------------- data */
/* Both objects are a cube with a tip on each side.  Corners (-,-,-) (+,-,-)
 * (+,+,-) (-,+,-) (-,-,+) (+,-,+) (+,+,+) (-,+,+), then the tips on
 * -z +z +x -x +y -y */
#define CORNER_A 5000
#define TIP_A 8500
#define CORNER_B 5940
#define TIP_B 10395
/* triangles: colour, v0, v1, v2 */
static const u8 tri_a[24 * 4] = {
    0x02,0,1,8, 0x04,1,2,8, 0x06,2,3,8, 0x08,3,0,8,
    0x0a,2,1,10, 0x0c,1,5,10, 0x0e,5,6,10, 0x10,6,2,10,
    0x12,2,6,12, 0x14,6,7,12, 0x16,7,3,12, 0x18,3,2,12,
    0x1a,0,3,11, 0x1c,3,7,11, 0x1e,7,4,11, 0x20,4,0,11,
    0x22,5,1,13, 0x24,1,0,13, 0x26,0,4,13, 0x28,4,5,13,
    0x2a,5,4,9, 0x2c,4,7,9, 0x2e,7,6,9, 0x30,6,5,9 };
static const u8 tri_b[24 * 4] = {
    0x04,0,1,8, 0x02,1,2,8, 0x04,2,3,8, 0x02,3,0,8,
    0x04,2,1,10, 0x02,1,5,10, 0x04,5,6,10, 0x02,6,2,10,
    0x04,2,6,12, 0x02,6,7,12, 0x04,7,3,12, 0x02,3,2,12,
    0x04,0,3,11, 0x02,3,7,11, 0x04,7,4,11, 0x02,4,0,11,
    0x04,5,1,13, 0x02,1,0,13, 0x04,0,4,13, 0x02,4,5,13,
    0x04,5,4,9, 0x02,4,7,9, 0x04,7,6,9, 0x02,6,5,9 };

/* sin with 3600 steps per circle, unit 32768 (the original's sintable16);
 * a >= 0 */
static s16 sin36(s16 a)
{
    u32 q = (u32)a << 10;
    s16 i, s, f;
    __asm__("divu.w %1,%0" : "+d"(q) : "dmi"((s16)3600) : "cc");
    i = q;
    f = mulu16(q >> 16, 37) >> 9;       /* 0-260 between two entries */
    s = k_sin(i);
    s += muls16(k_sin(i + 1) - s, f) >> 8;
    return s >= 16384 ? 32767 : s * 2;
}
static s16 cos36(s16 a) { return sin36(a + 900); }
static int sin255(int a) { return muls16(k_sin(a), 255) >> 14; }

/* rY*rX*rZ as in GLENZ/MATH.ASM, unit 32768; rz is always 0 here.
 * Angles >= 0; the original swaps x and y, too */
static void matrix_yxz(int rx, int ry, s16 *m)
{
    s16 xs = sin36(ry), xc = cos36(ry), ys = sin36(rx), yc = cos36(rx);
#define M(a, b) ((s16)(muls16((a), (b)) >> 15))
    m[0] = yc;
    m[1] = M(xs, ys);
    m[2] = -M(xc, ys);
    m[3] = 0;
    m[4] = xc;
    m[5] = xs;
    m[6] = ys;
    m[7] = -M(yc, xs);
    m[8] = M(xc, yc);
#undef M
}

/* ---------------------------------------------------------------- 3D */
struct pt { s16 x, y; };
void gl_project(const s16 *v, struct pt *p, struct va_pt *va, int floor, s16 *box);
void gl_faces(const s16 *f, const struct pt *p, s16 *area);
struct va_edge *gl_edges(const s16 *e, const u8 *planes, struct va_edge *to);
void gl_sort(const s16 *area, const u8 *blue, u8 *planes, u16 *white_list, u16 *blue_list, u16 **ends, int far);
u32 gl_split(const u16 *list, int n, u16 *out);
static struct pt pa[14], pb[14];
static struct { s16 x0, x1, y0, y1; } box;

/* An object's corners on the screen; floor: y is not more */
static void transform(struct pt *p, struct va_pt *va, const s16 *m, int corner, int tip,
                      int scale_x, int scale_y, int scale_z, int tx, int ty, int tz, int floor)
{
    s16 v[14 * 3], *q = v;
    s16 scale[3], ofs[3];
    int i;
    scale[0] = scale_x;
    scale[1] = muls16(scale_y, 213) >> 8;       /* (pixels are not square) */
    scale[2] = scale_z;
    ofs[0] = tx;
    ofs[1] = muls16(ty, 213) >> 8;
    ofs[2] = tz;
    for (i = 0; i < 3; i++, m += 3, q++) {
        s16 kc = muls16(corner, scale[i]) >> 9, kt = muls16(tip, scale[i]) >> 9, o = ofs[i];
        s16 x = muls16(m[0], kc) >> 15, y = muls16(m[1], kc) >> 15, z = muls16(m[2], kc) >> 15;
        s16 a = x + y, b = x - y, c;
        c = a + z;
        q[6 * 3] = o + c;
        q[0 * 3] = o - c;
        c = a - z;
        q[2 * 3] = o + c;
        q[4 * 3] = o - c;
        c = b + z;
        q[5 * 3] = o + c;
        q[3 * 3] = o - c;
        c = b - z;
        q[1 * 3] = o + c;
        q[7 * 3] = o - c;
        c = muls16(m[0], kt) >> 15;
        q[10 * 3] = o + c;
        q[11 * 3] = o - c;
        c = muls16(m[1], kt) >> 15;
        q[12 * 3] = o + c;
        q[13 * 3] = o - c;
        c = muls16(m[2], kt) >> 15;
        q[9 * 3] = o + c;
        q[8 * 3] = o - c;
    }
    gl_project(v, p, va, muls16(floor, 213) >> 8, &box.x0);
}

/* the area of a plane that object covers, together with what is in r */
static void cover(struct rect *r)
{
    s16 x0 = box.x0, x1 = box.x1, y0 = box.y0, y1 = box.y1;
    if (x0 < 0) x0 = 0;
    if (x1 > W - 1) x1 = W - 1;
    if (y0 < 0) y0 = 0;
    if (y1 > H) y1 = H;
    x0 >>= 4;
    x1 = (x1 >> 4) + 1;
    if (x1 <= x0 || y1 <= y0) return;
    if (r->h) {
        if (r->x < x0) x0 = r->x;
        if (r->x + r->w > x1) x1 = r->x + r->w;
        if (r->y < y0) y0 = r->y;
        if (r->y + r->h > y1) y1 = r->y + r->h;
    }
    r->x = x0;
    r->w = x1 - x0;
    r->y = y0;
    r->h = y1 - y0;
}

/* Each face has a colour, the planes it is in.  The original XORs the faces,
 * so an edge is in the planes in which its two faces differ.  Both objects
 * have the same faces and edges. */
static s16 face_p[24 * 3];              /* points as offsets */
static s16 edge_t[2][36][4];            /* points (in vpt), faces: objects A, B */
static u8 planes[24];
static u8 blue[24];                     /* object A: 1 = blue, 0 = white */
static struct va_pt vpt[28 + 72 * 2];
static struct va_edge vedge[72 * 2];

static void init_edges(void)
{
    int i, j, k, n = 0;
    for (i = 0; i < 24; i++) {
        blue[i] = tri_a[i * 4] >> 1 & 1;
        for (j = 0; j < 3; j++) {
            int a = tri_a[i * 4 + 1 + j], b = tri_a[i * 4 + 1 + (j + 1) % 3];
            face_p[i * 3 + j] = a * 4;
            a *= 8;
            b *= 8;
            for (k = 0; k < n; k++)
                if (edge_t[0][k][0] == b && edge_t[0][k][1] == a) break;
            if (k == n) {
                edge_t[0][n][0] = a;
                edge_t[0][n++][1] = b;
                edge_t[0][k][2] = i;
            } else {
                edge_t[0][k][3] = i;
            }
        }
    }
    for (k = 0; k < n; k++) {
        edge_t[1][k][0] = edge_t[0][k][0] + 14 * 8;
        edge_t[1][k][1] = edge_t[0][k][1] + 14 * 8;
        edge_t[1][k][2] = edge_t[0][k][2];
        edge_t[1][k][3] = edge_t[0][k][3];
    }
}

/* adds the edges of an object (0: A, 1: B) to the list */
static void add_edges(const struct pt *p, int o)
{
    struct va_edge *e = va_ce, *end = gl_edges(edge_t[o][0], planes, e), *to = e;
    static struct va_edge cut[36];
    static u8 out[28];
    int i, n = 0;
    va_ce = end;
    if (box.x0 >= 0 && box.x1 <= W - 1 && box.y0 >= 0 && box.y1 <= H)
        return;
    p -= o * 14;
    for (i = o * 14; i < o * 14 + 14; i++)
        out[i] = (u16)p[i].x > W - 1 || (u16)p[i].y > H;
    for (; e < end; e++) {
        if (out[e->a >> 3] | out[e->b >> 3])
            cut[n++] = *e;
        else
            *to++ = *e;
    }
    va_ce = to;
    for (e = cut; n--; e++) {
        const struct pt *a = p + (e->a >> 3), *b = p + (e->b >> 3);
        va_clip(a->x, a->y, b->x, b->y, e->planes, H);
    }
}

/* front face shade slots for object A */
static u8 slot_rgb[4][3];
static int lightshift = 9;

/* Up to 12 faces are visible, each with its own shade, for 3 colour slots.
 * The shade grows with the area seen, so errors are weighted with it: one
 * tint gets two slots (split at the best place), the other one. */
static void draw_a(void)
{
    static s16 area[24];
    static u16 lists[2][25];            /* level << 8 | face, brightest first */
    struct { u16 all, split, part[2]; } c[2];
    u16 *ends[2];
    u32 more[2];
    int k, m;
    gl_faces(face_p, pa, area);
    lists[0][0] = lists[1][0] = 0xffff;
    gl_sort(area, blue, planes, lists[0] + 1, lists[1] + 1, ends, lightshift != 9);
    for (k = 0; k < 2; k++) {
        int n = ends[k] - lists[k] - 1;
        c[k].all = c[k].split = c[k].part[0] = c[k].part[1] = 0;
        more[k] = n > 0 ? gl_split(lists[k] + 1, n, &c[k].all) : 0;
    }
    m = more[1] > more[0];              /* the tint with two slots */
    for (k = 1; k <= 3; k++) {          /* slots 1 and 2: tint m, 3: the other */
        int q = k == 3 ? 1 - m : m, l = k == 3 ? c[q].all : c[q].part[k - 1];
        const u16 *f = lists[q] + 1, *end = ends[q];
        if (k == 1) end = f + c[q].split;
        if (k == 2) f += c[q].split;
        slot_rgb[k][0] = q ? 7 : l;
        slot_rgb[k][1] = q ? l >> 1 : l;
        slot_rgb[k][2] = l;
        while (f < end)
            planes[*f++ & 255] = k << 3;
    }
}

/* The original's faces are 1 or 0 in front and 2 or 4 at the back.  Here 6 is
 * for 2 (see make_palette): the edges between back faces are in one plane
 * then, not in two. */
static void draw_b(void)
{
    static s16 area[24];
    const s16 *ar = area;
    const u8 *t = tri_b;
    u8 *q = planes;
    int i;
    gl_faces(face_p, pb, area);
    for (i = 0; i < 24; i++, t += 4)
        *q++ = *ar++ < 0 ? (t[0] == 2 ? 6 : 4) : t[0] >> 1 & 1;
}

/* ---------------------------------------------------------------- palette */
static u8 base[8][3];            /* colours of indices 0..7 (unfaded, 6 bits) */
static u8 base_new;              /* they have changed */
static int base_fade = 64;
static s16 with_b;               /* object B is there */

static void make_palette(int b)
{
    /* by twice the 6 bit value (+ up to 15 more, too bright): the colour's
     * bits; a quarter of the base colours, times 2 */
    static u16 bits[3][80];
    static s16 quarter[8][3];
    static u16 plain[8];
    static s16 fade = -1, coded = 0;
    u16 *cp = scr[b].col;
    int k, s, c;
    if (fade != base_fade || base_new || coded != with_b) {
        fade = base_fade;
        coded = with_b;
        base_new = 0;
        if (!bits[0][79])
            for (c = 0; c < 3; c++)
                for (k = 0; k < 80; k++)
                    bits[c][k] = (k > 63 ? 15 : (k * 61 + 128) >> 8) << (8 - 4 * c);
        for (k = 0; k < 8; k++) {
            const u8 *rgb = base[with_b && (k & 2) ? k ^ 4 : k];
            u16 col = 0;
            for (c = 0; c < 3; c++) {
                col = col << 4 | (mulu16(mulu16(rgb[c], base_fade), 61) + 8192) >> 14;
                quarter[k][c] = (rgb[c] >> 2) * 2;
            }
            plain[k] = col;
        }
    }
    for (k = 0; k < 8; k++)
        cp[k * 2] = plain[k];
    for (s = 1; s < 4; s++) {
        const u16 *r = bits[0] + slot_rgb[s][0], *g = bits[1] + slot_rgb[s][1], *bl = bits[2] + slot_rgb[s][2];
        const s16 *q = quarter[0];
        cp += 16;
#define AT(p, o) (*(const u16 *)((const u8 *)(p) + (o)))
        for (k = 0; k < 8; k++, q += 3, cp += 2)
            *cp = AT(r, q[0]) | AT(g, q[1]) | AT(bl, q[2]);
        cp -= 16;
#undef AT
    }
}

static u32 *copper_head(u32 *c)
{
    *c++ = CMOVE(R_DIWSTRT, 0x2c81);
    *c++ = CMOVE(R_DIWSTOP, 0x2cc1);
    *c++ = CMOVE(R_DDFSTRT, 0x0038);
    *c++ = CMOVE(R_DDFSTOP, 0x00d0);
    *c++ = CMOVE(R_BPLCON1, 0);
    *c++ = CMOVE(R_BPLCON2, 0);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    return c;
}

static u32 *plane_pointers(u32 *c, u32 a, int n)
{
    int i;
    for (i = 0; i < n; i++, a += BPR) {
        *c++ = CMOVE(R_BPL1PTH + i * 4, a >> 16);
        *c++ = CMOVE(R_BPL1PTH + i * 4 + 2, a & 0xffff);
    }
    return c;
}

static void build_copper(int b)
{
    u32 *c = copper_head(scr[b].cop);
    int i;
    *c++ = CMOVE(R_BPL1MOD, STRIDE - BPR);
    *c++ = CMOVE(R_BPL2MOD, STRIDE - BPR);
    scr[b].col = (u16 *)c + 1;
    for (i = 0; i < 32; i++)
        *c++ = CMOVE(R_COLOR00 + i * 2, 0);
    c = plane_pointers(c, (u32)scr[b].buf, 5);
    *c++ = CWAIT(LINE0, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x5200);
    *c++ = CWAIT_PAL;
    *c++ = CWAIT((LINE0 + H) & 0xff, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *c++ = CMOVE(R_COLOR00, 0);
    *c++ = CEND;
}

/* ---------------------------------------------------------------- phases */
static u32 t70_0;
static int t70(void) { return (k_frames - t70_0) * 7 / 5; }

/* 1. Black bars close the title picture while it fades to grey (ZOOMER.C
 * zoomer2); a grey strip is left, from which the plate drops. */
static void zoomer(void)
{
    const u8 *m = k_msg[1];
    const u8 *pic = (const u8 *)*(const u32 *)m;
    const u16 *tcol = (const u16 *)(m + 4);
    u32 *cop[2], *c;
    int cur = 0, zy = 0, zya = 0, frame = 0, steps = 0, i;
    cop[0] = k_alloc(80 * 4);
    cop[1] = k_alloc(80 * 4);
    t70_0 = k_frames;
    while (zy < 260 && !k_exit()) {
        int target = t70();
        while (steps < target && zy < 260) {
            zya++;
            zy += zya / 4;
            if (zy > 260) zy = 260;
            frame++;
            steps++;
        }
        {
            int f = frame > 32 ? 32 : frame, top = zy / 2, bot = (125 * zy / 260) / 2;
            c = cop[cur ^= 1];
            *c++ = CMOVE(R_DIWSTRT, 0x2c81);
            *c++ = CMOVE(R_DIWSTOP, 0x2cc1);
            *c++ = CMOVE(R_DDFSTRT, 0x0038);
            *c++ = CMOVE(R_DDFSTOP, 0x00d0);
            *c++ = CMOVE(R_BPL1MOD, 0);
            *c++ = CMOVE(R_BPL2MOD, 0);
            *c++ = CMOVE(R_BPLCON0, 0x0200);
            *c++ = CMOVE(R_COLOR00, 0);
            for (i = 1; i < 32; i++) {
                u16 tc = tcol[i];
                int r = (((tc >> 8) & 15) * (32 - f) + (30 * 15 / 63) * f) >> 5;
                int g = (((tc >> 4) & 15) * (32 - f) + (30 * 15 / 63) * f) >> 5;
                int b = ((tc & 15) * (32 - f) + (30 * 15 / 63) * f) >> 5;
                *c++ = CMOVE(R_COLOR00 + i * 2, (r << 8) | (g << 4) | b);
            }
            for (i = 0; i < 5; i++) {
                u32 a = (u32)pic + i * PL + top * BPR;
                *c++ = CMOVE(R_BPL1PTH + i * 4, a >> 16);
                *c++ = CMOVE(R_BPL1PTH + i * 4 + 2, a & 0xffff);
            }
            *c++ = CWAIT(LINE0 + top, 0x07);
            if (top < H - bot) {
                *c++ = CMOVE(R_BPLCON0, 0x5200);
                if (LINE0 + H - bot > 255) *c++ = CWAIT_PAL;
                *c++ = CWAIT((LINE0 + H - bot) & 0xff, 0x07);
                *c++ = CMOVE(R_BPLCON0, 0x0200);
            }
            *c++ = CEND;
            k_set_copper(cop[cur]);
        }
        k_waitvbl();
    }
}

/* 2. The plate drops and bounces: its rows, scaled vertically.  While it
 * moves the copper picks the rows. */
static u8 *plate;                       /* two interleaved planes */
#define PLATE_ROWS 108

/* the plate's row for each line from line 130 + y / 2; returns the lines */
static int plate_rows(int y, u8 *row)
{
    int n = y, i;
    u16 c = 0, step = y ? 25600 / y : 0;
    for (i = 0; i < n; i++, c += step)
        *row++ = c >> 8;
    for (i = 0; i < 8; i++)
        *row++ = 100 + i;
    return n + 8;
}

static void show_plate(u32 *c0, int y)
{
    static u8 row[256];
    int n = plate_rows(y, row), top = 130 + y / 2, i;
    u32 *c = copper_head(c0);
    if (n > H - top) n = H - top;
    for (i = 0; i < 4; i++)
        *c++ = CMOVE(R_COLOR00 + i * 2, scr[0].col[i * 2]);
    c = plane_pointers(c, (u32)plate + row[0] * 2 * BPR, 2);
    for (i = 0; i < n; i++) {
        int l = LINE0 + top + i;
        s16 mod = (i == n - 1 ? 0 : (row[i + 1] - row[i]) * 2 * BPR) - BPR;
        if (l == 256) *c++ = CWAIT_PAL;
        *c++ = CWAIT(l & 0xff, 0x07);
        if (!i) *c++ = CMOVE(R_BPLCON0, 0x2200);
        *c++ = CMOVE(R_BPL1MOD, mod);
        *c++ = CMOVE(R_BPL2MOD, mod);
    }
    if (LINE0 + top + n == 256) *c++ = CWAIT_PAL;
    *c++ = CWAIT((LINE0 + top + n) & 0xff, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *c++ = CEND;
    k_set_copper(c0);
}

static u32 *plate_cop[2];
static void plate_init(void)
{
    int i;
    plate = k_alloc(PLATE_ROWS * 2 * BPR);
    for (i = 0; i < PLATE_ROWS; i++) {
        memcpy(plate + i * 80, plate0 + i * BPR, BPR);
        memcpy(plate + i * 80 + 40, plate1 + i * BPR, BPR);
    }
    for (i = 0; i < 2; i++)
        plate_cop[i] = k_alloc((32 + 80 * 3) * 4);
    for (i = 0; i < 8; i++) {
        base[i][0] = plate_pal[(i & 3) * 3];
        base[i][1] = plate_pal[(i & 3) * 3 + 1];
        base[i][2] = plate_pal[(i & 3) * 3 + 2];
    }
    base_fade = 64;
    base_new = 1;
    make_palette(0);
}

static void plate_bounce(void)
{
    static u8 row[256];
    int yy = 0, ya = 0, steps = 0, done = 0, i, n, b, cur = 0;
    t70_0 = k_frames;
    while (!done && !k_exit()) {
        int target = t70();
        while (steps < target && !done) {
            ya++;
            yy += ya;
            if (yy > 48 * 16) {
                yy -= ya;
                ya = -ya * 2 / 3;
                if (ya > -4 && ya < 4) done = 1;
            }
            steps++;
        }
        cur ^= 1;
        show_plate(plate_cop[cur], yy / 16);
        k_waitvbl();
        if (steps)
            k_release_old();                /* the title picture */
    }
    /* the final position stays in the buffers */
    n = plate_rows(yy / 16, row);
    for (b = 0; b < 3; b++) {
        u8 *d = scr[b].buf + (130 + yy / 32) * STRIDE;
        for (i = 0; i < n && 130 + yy / 32 + i < H; i++, d += STRIDE)
            memcpy(d, plate + row[i] * 80, 80);
    }
}

/* ---------------------------------------------------------------- movement */
static s16 frame;                       /* 70 Hz steps, as in the original */
static s16 rx, ry, ypos = -9000, yposa;
static s16 boingm = 6, boingd = 7, jello, jelloa;
static s16 xscale = 120, yscale = 120, zscale = 120, bscale;

static void step(void)
{
    s16 a, i;
    frame++;
    rx += 32;
    if (rx >= 3 * 3600) rx -= 3 * 3600;
    ry += 7;
    if (ry >= 3 * 3600) ry -= 3 * 3600;
    if (frame > 800) {
        if (frame > 1220 + 789) {
            if (xscale > 0) xscale--;
            if (yscale > 0) yscale--;
            if (zscale > 0) zscale--;
            if (bscale > 0) bscale--;
        } else {
            if (bscale < 180) bscale += 2;
        }
        if (bscale > xscale) lightshift = 10;
    } else {
        if (frame < 640 + 70) {
            yposa += 31;
            a = va_div(yposa, 40);
            ypos += a;
            if (ypos > -300) {
                ypos -= a;
                yposa = va_div(muls16(-yposa, boingm), boingd);
                boingm += 2;
                boingd++;
            }
            if (ypos > -900 && yposa > 0) {
                jello = va_div(muls16(ypos + 900, 5), 3);
                jelloa = 0;
            }
        } else {
            if (ypos > -2800) ypos -= 16;
            else if (ypos < -2800) ypos += 16;
        }
        a = va_div(jello, 30);
        yscale = xscale = 120 + a;
        zscale = 120 - a;
        a = jello;
        jello += jelloa;
        if ((a < 0 && jello > 0) || (a > 0 && jello < 0))
            jelloa = va_div(muls16(jelloa, 5), 6);
        jelloa -= va_div(jello, 20);
    }
    /* background fades */
    if (frame > 1280 + 789) {
        a = 1280 + 789 + 64 - frame;
        base_fade = a < 0 ? 0 : a;
    } else if (frame > 700) {
        if (frame < 765) {
            base_fade = 764 - frame;
        } else if (frame < 790) {
            /* the plate goes, two rows at a time */
            for (i = 0; i < 3; i++) {
                u8 *d = scr[i].buf + (150 + (frame - 765) * 2) * STRIDE;
                memset(d, 0, 2 * BPR);
                memset(d + STRIDE, 0, 2 * BPR);
            }
            if (frame == 786)
                for (base_new = 1, i = 0; i < 8; i++) {
                    base[i][0] = (i & 1 ? 10 : 0) + (i & 2 ? 30 : 0) + (i & 4 ? 20 : 0);
                    base[i][1] = 0;
                    base[i][2] = 0;
                }
        } else if (frame < 795) {
            base_fade = 64;
        }
    }
}

/* where the objects are */
static s16 oxp, oyp, ozp, oxb, oyb, ozb;

static void positions(void)
{
    s16 a, b;
    if (frame <= 900) return;
    a = b = frame - 900;
    if (b > 50) b = 50;
    oxp = va_div(muls16(sin255(a * 3), b), 10);
    oyp = va_div(muls16(sin255(a * 5), b), 10);
    ozp = muls16(sin255(a * 4) / 2 + 128, b) / 16;
    if (frame > 1800) {
        a = frame - 1800 + 64;
        if (a > 1024) a = 1024;
        oxb = va_div(muls16(-sin255(a * 6), a), 40);
        oyb = va_div(muls16(-sin255(a * 7), a), 40);
        ozb = va_div(muls16(sin255(a * 8) + 128, a), 40);
        b = frame - 1800;
        if (b > 99) b = 99;
        oyp -= muls16(b, b) / 2;
    } else {
        oxb = -sin255(a * 6);
        oyb = -sin255(a * 7);
        ozb = sin255(a * 8) + 128;
    }
}

#ifdef GLPROF
/* per picture: field, then the screen lines each step took */
static u16 *prof;
static u32 prof_t;
static u32 prof_now(void)
{
    u32 f; u16 v, h, w;
    do { f = k_frames; v = VPOSR & 1; h = VHPOSR >> 8; w = VPOSR & 1; } while (f != k_frames || v != w);
    return f * 313 + (v << 8 | h);
}
static void mark(int n, int i)
{
    u32 t = prof_now();
    if (!prof) { prof = k_alloc(1500 * 16 + 16); ((u32 *)prof)[0] = 0x50524f46; ((u32 *)prof)[1] = 0x43554245; prof += 8; }
    if (n < 1500) prof[n * 8 + i] = i ? t - prof_t : k_frames;
    prof_t = t;
}
#else
#define mark(n, i)
#endif

void part_main(void)
{
    static struct va_scr lines;
    int i, n, b, done70 = 0, repeat;
    u32 t0;
    s16 m[9];

    init_edges();
    k_hold_old();
    for (b = 0; b < 3; b++) {
        scr[b].buf = k_alloc(PL * 5);
        scr[b].cop = k_alloc(80 * 4);
        scr[b].ready.cop = scr[b].cop;
        scr[b].ready.after = -32768;
        build_copper(b);
    }
    va_screen(&lines, STRIDE, MIDDLE);
    plate_init();
    while (!k_exit() && k_mus_plus() < -19 && !k_mus_after(2, 45))
        k_waitvbl();
    k_mus_frame = 0;
    zoomer();
    plate_bounce();
    while (!k_exit() && k_mus_frame < 333)
        k_waitvbl();

    for (i = 0; i < 8; i++) {
        const u8 *src = (i & 4) ? plate_back : plate_pal;
        base[i][0] = src[(i & 3) * 3];
        base[i][1] = src[(i & 3) * 3 + 1];
        base[i][2] = src[(i & 3) * 3 + 2];
    }
    base_new = 1;
    bq_start();
    t0 = k_frames;
    for (n = b = 0; frame < 7000 && !k_exit(); n++, b = b == 2 ? 0 : b + 1) {
        struct rect r[5];
        mark(n, 0);
        /* until the picture before the last one is on the screen */
        while (bq_shown < n - 2)
            ;
        i = k_mus_plus();
        if (i < 0 && i > -16) break;
        /* 70 Hz steps since the start, counted exactly */
        repeat = (k_frames - t0) * 7 / 5 - done70;
        done70 += repeat;
        mark(n, 1);
        while (repeat-- > 0)
            step();
        positions();
        mark(n, 2);
        memset(r, 0, sizeof r);
        va_cpt = vpt + 28;
        va_coff = 28 * 8;
        va_ce = vedge;
        if (xscale > 4) {
            matrix_yxz(rx, ry, m);
            transform(pa, vpt, m, CORNER_A, TIP_A, xscale, yscale, zscale, oxp, ypos + 1500 + oyp, 7500 + ozp,
                      frame < 800 ? 1500 : 32767);
            cover(&r[2]);
            r[3] = r[4] = r[2];
            draw_a();
            add_edges(pa, 0);
        }
        mark(n, 3);
        with_b = frame > 800;
        if (with_b && bscale > 4) {
            matrix_yxz(3600 - va_div(rx, 3), 3600 - va_div(ry, 3), m);
            transform(pb, vpt + 14, m, CORNER_B, TIP_B, bscale, bscale, bscale, oxb, ypos + 1500 + oyb, 7500 + ozb,
                      32767);
            cover(&r[0]);
            r[1] = r[0];
            cover(&r[2]);
            draw_b();
            add_edges(pb, 1);
        }
        make_palette(b);
        mark(n, 4);
        bq_wait();
        mark(n, 5);
        va_setup(STRIDE);
        va_draw(vedge, va_ce - vedge, vpt, scr[b].buf + MIDDLE, &lines);
        mark(n, 6);
        for (i = 0; i < 5; i++) {
            scr[b].used[i] = r[i];
            if (r[i].h <= 0) continue;
            bq_area(&scr[b].fill[i], &scr[b].clear[i], (u32)scr[b].buf + i * BPR, STRIDE, &r[i]);
            bq_put(&scr[b].fill[i]);
        }
        scr[b].ready.n = n;
        bq_put(&scr[b].ready);
        i = b == 2 ? 0 : b + 1;
        for (repeat = 0; repeat < 5; repeat++)
            if (scr[i].used[repeat].h > 0) {
                scr[i].clear[repeat].after = n - 1;
                bq_put(&scr[i].clear[repeat]);
            }
        bq_go();
        mark(n, 7);
    }
    bq_stop();
    k_set_copper(k_empty_copper);
    k_waitvbl();
}
