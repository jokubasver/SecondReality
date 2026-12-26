/*
 * Vector animation player.
 *
 * The flights of the VISU parts always run the same way, so everything up
 * to the visible outlines is worked out when building (tools/planarmap.py,
 * tools/vecanim.py): points on whole pixels and the edges between them, for
 * every picture that is shown.  Here the blitter draws the outlines, one dot
 * per row, into the bitplanes in which the colours on their two sides
 * differ, and one fill per plane turns them into areas: no pixel is painted
 * twice.
 *
 * Three buffers and a queue of blits run by the blitter's interrupt: while
 * one picture is filled and the next buffer cleared, the CPU works out the
 * lines of the next picture.
 *
 * Streams, per picture:
 *   head    fields to the next picture - 1 << 6 | colours n, planes with a
 *           new area, per such plane { first word, words, first row, rows },
 *           n * { number, r, g << 4 | b }
 *   bits    Huffman codes, the rare values as they are (vecasm.S):
 *           points in use (9 bits);
 *           common change of the ways of all points; per point (of the last
 *           picture) the change of its way: they move on by it;
 *           edges that end: way back in the list, 0 = no more;
 *           new points: way to the number, x, y against the last one; 0;
 *           new edges as chains: point, { planes, point }, 0; no more
 */
#include "vecplay.h"

#define MAXPT 512
#define MAXEDGE 512
#define PLANES 5

struct va_pt { s16 x, y; s32 way; };
struct va_edge { s16 a, b, planes; };       /* points as byte offsets */
struct va_scr { u16 row[256]; u32 column[320]; };
struct va_dec {                             /* see vecasm.S */
    const u16 *bits;
    u32 buf;
    s16 left, npt;
    struct va_edge *end;
    const u16 *tab;
    struct va_pt *pt;
    s16 *open;                              /* planes of the edges at a point */
};

void va_decode(struct va_dec *d);
u16 *va_edges(const struct va_edge *e, int n, const struct va_pt *p, u16 *list, const struct va_scr *t);
void va_lines(const u16 *list, const u16 *end, u8 *planes);
void va_draw(const struct va_edge *e, int n, const struct va_pt *p, u8 *planes, const struct va_scr *t);

u8 *va_buf[3];
u32 *va_cop[3];
void (*va_colours)(int b, const u16 *pal);

static struct va_anim A;
static const u8 *head;
static struct va_dec dec;
static struct va_pt pt[MAXPT];
static s16 open[MAXPT * 4];                 /* (as far apart as the points) */
static struct va_edge edge[MAXEDGE];
static u16 list[MAXEDGE * 8];
static struct va_scr scr;
static u16 pal[32];
static int key, fields, stride;

struct rect { u8 x, w, y, h; };
static struct rect now[PLANES], used[3][PLANES];

/* pictures: number n is in buffer n % 3 */
static int n_drawn;
static volatile int n_ready, n_shown, stalled;
static u32 t_last, t_due[3];
static int started;

/* ------------------------------------------------ blits in the background */
struct blit { u32 con, src, dst; u16 mod, size; s16 after, ready; };
#define NBLIT 16
static struct blit q[NBLIT];
static volatile u16 q_head, q_tail;
static volatile u8 q_busy;

static void blit_next(void)
{
    while (q_head != q_tail) {
        struct blit *b = &q[q_tail & (NBLIT - 1)];
        if (b->after >= n_shown) {          /* that picture is still in the buffer */
            stalled = 1;
            return;
        }
        q_tail++;
        if (b->ready >= 0) {
            n_ready = b->ready + 1;
            continue;
        }
        BLTCON0 = b->con >> 16;
        BLTCON1 = b->con;
        BLTAFWM = 0xffff;
        BLTALWM = 0xffff;
        BLTAPT = b->src;
        BLTDPT = b->dst;
        BLTAMOD = b->mod;
        BLTDMOD = b->mod;
        BLTSIZE = b->size;
        return;
    }
    q_busy = 0;
}

/* blitter ready (interrupt) */
static void blit_done(void)
{
    if (q_busy && !stalled && k_blit_ended())
        blit_next();
}

static struct blit *put(void)
{
    struct blit *b = &q[q_head & (NBLIT - 1)];
    b->after = -1;
    b->ready = -1;
    return b;
}

static void put_rects(const struct rect *r, u8 *buf, int fill, int after)
{
    int p;
    for (p = 0; p < A.planes; p++, r++) {
        struct blit *b;
        u32 a = (u32)buf + p * 40;
        if (!r->h) continue;
        b = put();
        b->after = after;
        b->size = (r->h << 6) | r->w;
        b->mod = stride - 2 * r->w;
        if (fill) {
            a += mulu16(r->y + r->h - 1, stride) + (r->x + r->w - 1) * 2;
            b->con = 0x09f00012;            /* exclusive fill, backwards */
            b->src = a;
        } else {
            a += mulu16(r->y, stride) + r->x * 2;
            b->con = 0x01000000;
        }
        b->dst = a;
        q_head++;
    }
}

/* starts the queue if it is not running (interrupts off) */
static void kick(void)
{
    if (!q_busy) {
        q_busy = 1;
        stalled = 0;
        blit_next();
    }
}

/* The picture changes in the field in which the interrupt comes: the copper
 * jumps to the picture's list itself, in line SWITCH.  (Not by COPJMP1 from
 * here: a copper restart by the CPU while the blitter is running can damage
 * the blitter's pointers, and it goes on writing somewhere else.) */
#ifdef SCENES
#define SWITCH 0x2b                     /* (just below the line of scene.c) */
#else
#define SWITCH 0x20
#endif
static u32 *cop_switch;

static void vbl(void)
{
    /* (should the end of a blit ever be missed) */
    if (q_busy && !stalled && !(DMACONR & DMAF_BLTDONE) && !(INTREQR & INTF_BLIT))
        blit_next();
    if (started && n_shown < n_ready && (s32)(k_frames - t_due[n_shown % 3]) >= 0) {
        u32 c = (u32)va_cop[n_shown % 3];
        if ((VPOSR & 1) || (VHPOSR >> 8) >= SWITCH - 3)
            return;                         /* late: the copper has read it */
        cop_switch[1] = CMOVE(R_COP2LCH, c >> 16);
        cop_switch[2] = CMOVE(R_COP2LCH + 2, c & 0xffff);
        if (!n_shown)
            k_set_copper(cop_switch);
#ifdef FPSSTAT
        {
            static u32 last;
            k_stat(k_frames - last);
            last = k_frames;
        }
#endif
        n_shown++;
        if (stalled) {
            stalled = 0;
            blit_next();
        }
    }
}

static void next_key(void)
{
    const u8 *s = head;
    int n = *s++, i, k;
    fields = (n >> 6) + 1;
    k = *s++;
    for (i = 0; k; i++, k >>= 1)
        if (k & 1) {
            now[i].x = *s++;
            now[i].w = *s++;
            now[i].y = *s++;
            now[i].h = *s++;
        }
    for (n &= 63; n--; s += 3)
        pal[s[0]] = s[1] << 8 | s[2];
    head = s;
    va_decode(&dec);
    key++;
}

/* -------------------------------------------------------------- pictures */
void va_init(const struct va_anim *a)
{
    int i;
    A = *a;
    stride = A.planes * 40;
    head = A.head;
    memset(pt, 0, sizeof(pt));
    memset(open, 0, sizeof(open));
    memset(pal, 0, sizeof(pal));
    dec.bits = A.bits + 2;
    dec.buf = *(const u32 *)A.bits;
    dec.left = 16;
    dec.npt = 0;
    dec.end = edge;
    dec.tab = A.tab;
    dec.pt = pt;
    dec.open = open;
    for (i = 0; i < 256; i++)
        scr.row[i] = i * stride;
    for (i = 0; i < 320; i++)
        scr.column[i] = (u32)((i & 15) << 12 | 0x0b4a) << 16 | (i >> 4) * 2;
    key = 0;
    n_drawn = n_ready = n_shown = 0;
    started = 0;
    cop_switch = k_alloc(5 * 4);
    cop_switch[0] = CWAIT(SWITCH, 0x07);
    cop_switch[1] = CMOVE(R_COP2LCH, 0);    /* (filled in by vbl) */
    cop_switch[2] = CMOVE(R_COP2LCH + 2, 0);
    cop_switch[3] = CMOVE(R_COPJMP2, 0);
    cop_switch[4] = CEND;
    k_blit_hook = blit_done;
    k_vbl_hook = vbl;
}

static u32 base;                            /* k_frames when the animation started */

/* how many fields the next picture will be late */
static int late(u32 t)
{
    return started ? (int)(k_frames - base + 1 - t) : 0;
}

/* Hands the picture over: it is filled and shows up at its time; the next
 * buffer is cleared as soon as its picture is off the screen. */
static void finish(int fill)
{
    int b = n_drawn % 3;
    if (n_drawn == 1) {
        /* two pictures are ready: go */
        base = t_due[0] = k_frames + 1;
        started = 1;
    }
    t_due[b] = base + t_last;
    if (fill)
        put_rects(now, va_buf[b], 1, -1);
    put()->ready = n_drawn;
    q_head++;
    n_drawn++;
    b = n_drawn % 3;
    if (n_drawn >= 3)
        put_rects(used[b], va_buf[b], 0, n_drawn - 2);
    INTREQ = INTF_BLIT;
    INTREQ = INTF_BLIT;
    INTENA = INTF_SETCLR | INTF_BLIT;
    k_set_ipl(3);
    kick();
    k_set_ipl(0);
}

/* until the last picture is filled and the next buffer cleared (or, when there
 * was nothing in it, just off the screen) */
static void wait_queue(void)
{
    while (q_busy || (n_drawn > 2 && n_shown < n_drawn - 1))
        ;
    INTENA = INTF_BLIT;
    k_wait_blitter();
}

#ifdef VAPROF
/* per picture: time (lines of the screen), decoding, lines worked out,
 * waiting, drawing; field, points, edges */
#define PROFN 1300
static u16 *prof;
static u32 prof_t;
static u32 prof_now(void)
{
    u32 f; u16 v, h;
    do { f = k_frames; v = VPOSR & 1; h = VHPOSR >> 8; } while (f != k_frames);
    return f * 313 + (v << 8 | h);
}
static void prof_mark(int n)
{
    u32 t = prof_now();
    if (!prof) { prof = k_alloc(PROFN * 16 + 16); ((u32 *)prof)[0] = 0x50524f46; ((u32 *)prof)[1] = 0x56415031; prof += 8; }
    if (n_drawn < PROFN) prof[n_drawn * 8 + n] = n ? t - prof_t : t;
    prof_t = t;
}
#else
#define prof_mark(n)
#endif

int va_frame(void)
{
    int b = n_drawn % 3, n;
    u16 *end = list;
    k_free_old();
    prof_mark(0);
    do {
        u32 t = key ? t_last + fields : 0;
        if (key >= A.keys)
            return 0;
        next_key();
        t_last = t;
    } while (late(t_last) > 3 && key < A.keys);     /* (much too slow: leave some out) */
    n = dec.end - edge;
    prof_mark(1);
    /* while the last picture is still being filled the CPU can prepare the
     * lines; else it does so between them */
    if (n && q_busy)
        end = va_edges(edge, n, pt, list, &scr);
    prof_mark(2);
    wait_queue();
    prof_mark(3);
    va_colours(b, pal);
    BLTAFWM = 0xffff;
    BLTALWM = 0xffff;
    BLTADAT = 0x8000;
    BLTBDAT = 0xffff;
    BLTCMOD = stride;
    BLTDMOD = stride;
    BLTAPT = 0;
    if (end != list)
        va_lines(list, end, va_buf[b]);
    else
        va_draw(edge, n, pt, va_buf[b], &scr);
    prof_mark(4);
#ifdef VAPROF
    if (n_drawn < PROFN) {
        prof[n_drawn * 8 + 5] = t_last;
        prof[n_drawn * 8 + 6] = dec.npt;
        prof[n_drawn * 8 + 7] = n | fields << 12;
    }
#endif
    memcpy(used[b], now, sizeof(now));
    finish(1);
    return 1;
}

u32 va_next(void)
{
    t_last = n_drawn ? t_last + 1 : 0;
    if (late(t_last) > 1)
        t_last += late(t_last);
    return t_last;
}

int va_picture(int x, int w, int y, int h)
{
    int b = n_drawn % 3, i;
    wait_queue();
    for (i = 0; i < A.planes; i++) {
        used[b][i].x = x;
        used[b][i].w = w;
        used[b][i].y = y;
        used[b][i].h = h;
    }
    return b;
}

void va_ready(void) { finish(0); }

void va_end(void)
{
    if (n_drawn < 2) {
        base = k_frames;
        started = 1;
    }
    while (n_shown < n_drawn)
        ;
    while (q_busy)
        ;
    INTENA = INTF_BLIT;
    k_vbl_hook = NULL;
    k_blit_hook = NULL;
}
