/*
 * Vector animation player.
 *
 * The flights of the VISU parts always run the same way, so everything up
 * to the visible outlines is worked out when building (tools/planarmap.py,
 * tools/vecanim.py).  Here the blitter draws the outlines, one dot per row,
 * into the bitplanes in which the colours on their two sides differ, and
 * one fill per plane turns them into areas: no pixel is painted twice.
 *
 * Key frames hold points and edges; in between the points move in straight
 * lines, so pictures can be made for every screen refresh.
 *
 * Three buffers and a queue of blits run by the blitter's interrupt: while
 * one picture is filled and the next buffer cleared, the CPU works out the
 * lines of the next picture.
 *
 * Streams, per key frame:
 *   pal     n << 4 | step, n * { index << 4 | r, g << 4 | b },
 *           per plane { first word, words, first row, rows } (area with dots);
 *           step = screen refreshes between pictures on a plain A500
 *   pts     n, n * point that ends; n0, n1, (n0 + n1) * { x, y } new points
 *           (x + 256 for the last n1), they take the lowest free numbers
 *   edges   n, n * gap to the next edge that ends (0 = 255 more), in the
 *           order the edges are kept, counting those that end with a point;
 *           { planes << 4 | n, n * { point, point } } new edges, 0
 *   moves   per point the way to the next key frame: change against the
 *           last one, x << 4 | y, or 0x88, x, y (a new point: against the
 *           point before it)
 */
#include "vecplay.h"

#define MAXPT 256
#define MAXEDGE 512

struct va_pt { s16 x, y, dx, dy; };         /* 1/64 pixel, per field */
struct va_scr { s16 y, x, off, con; };
struct va_edge { s16 a, b, planes; };       /* points as byte offsets */

void va_points(struct va_pt *p, struct va_scr *s, int n, int adv, const u16 *row);
u16 *va_edges(const struct va_edge *e, int n, const struct va_scr *s, u16 *list);
void va_lines(const u16 *list, const u16 *end, u8 *planes);

u8 *va_buf[3];
u32 *va_cop[3];
void (*va_colours)(int b, const u16 *pal);

static struct va_anim A;
static const u8 *s_pal, *s_pts, *s_edges, *s_moves;
static struct va_pt pt[MAXPT];
static struct va_scr scr[MAXPT];
static s16 px[MAXPT], py[MAXPT];            /* place in the key frame */
static s8 mx[MAXPT], my[MAXPT];             /* way to the next one */
static u8 live[MAXPT], gone[MAXPT];
static struct va_edge edge[MAXEDGE];
static u16 list[MAXEDGE * 8];
static u16 row[256];
static s16 speed[256];
static u16 pal[16];
static int nedge, npt, key, sub, step, stride;
static u32 at;                              /* field the points are at */

struct rect { u8 x, w, y, h; };
static struct rect now[4], used[3][4];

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
    /* (a late request of the last line must not start the next one) */
    if (q_busy && !stalled && !(DMACONR & DMAF_BLTDONE))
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
#define SWITCH 0x20
static u32 *cop_switch;

static void vbl(void)
{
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

/* ------------------------------------------------------------ key frames */
static void next_key(void)
{
    int n, i, k;
    const u8 *s;
    /* the points have arrived */
    for (i = 0; i < npt; i++) {
        px[i] += mx[i];
        py[i] += my[i];
    }
    /* colours, areas */
    s = s_pal;
    n = *s >> 4;
    step = *s++ & 15;
    while (n--) {
        pal[s[0] >> 4] = ((s[0] & 15) << 8) | s[1];
        s += 2;
    }
    for (i = 0; i < A.planes; i++, s += 4) {
        now[i].x = s[0];
        now[i].w = s[1];
        now[i].y = s[2];
        now[i].h = s[3];
    }
    s_pal = s;
    /* points and edges that end */
    s = s_pts;
    n = *s++;
    for (i = 0; i < n; i++) {
        live[s[i]] = 0;
        gone[s[i]] = 1;
    }
    {
        const u8 *g = s_edges;
        struct va_edge *e = edge, *d = edge;
        int left = *g++, gap = -1;
#define GAP() do { gap = -1; if (left) { gap = 0; for (;;) { left--; if (*g) break; g++; gap += 255; } gap += *g++; } } while (0)
        GAP();
        for (i = nedge; i > 0; i--, e++) {
            if (--gap == 0) {
                GAP();
                continue;
            }
            if (gone[e->a >> 3] | gone[e->b >> 3])
                continue;
            *d++ = *e;
        }
        while ((k = *g++) != 0) {
            n = k & 15;
            k >>= 4;
            while (n--) {
                d->a = g[0] << 3;
                d->b = g[1] << 3;
                d->planes = k;
                d++;
                g += 2;
            }
        }
        nedge = d - edge;
        s_edges = g;
    }
    n = s_pts[0];
    for (i = 0; i < n; i++)
        gone[s[i]] = 0;
    s += n;
    /* new points */
    {
        int hi = 0, m;
        i = 0;
        for (m = s[0], n = s[1], s += 2; ; m = n, n = 0) {
            while (m--) {
                while (live[i]) i++;
                live[i] = 2;
                px[i] = hi + s[0];
                py[i] = s[1];
                s += 2;
            }
            if (hi) break;
            hi = 256;
        }
        if (i >= npt) npt = i + 1;
    }
    s_pts = s;
    /* where they go */
    s = s_moves;
    {
        int lx = 0, ly = 0;
        for (i = 0; i < npt; i++) {
            u8 c;
            if (!live[i]) {
                mx[i] = my[i] = 0;
                pt[i].dx = pt[i].dy = 0;
                continue;
            }
            if (live[i] == 1) {
                lx = mx[i];
                ly = my[i];
            }
            live[i] = 1;
            c = *s++;
            if (c == 0x88) {
                lx = (s8)*s++;
                ly = (s8)*s++;
            } else {
                lx += (s8)c >> 4;
                ly += (s8)(c << 4) >> 4;
            }
            mx[i] = lx;
            my[i] = ly;
            pt[i].x = px[i] << 6;
            pt[i].y = py[i] << 6;
            pt[i].dx = speed[(u8)lx];
            pt[i].dy = speed[(u8)ly];
        }
    }
    s_moves = s;
}

/* moves the points on to field f of the animation; 0 = over */
static int advance(u32 f)
{
    int n;
    n = f - at;
    at = f;
    while (n + sub >= A.fields) {
        n -= A.fields - sub;
        if (++key >= A.keys - 1)
            return 0;
        next_key();
        sub = 0;
    }
    sub += n;
    while (n > 2) {
        va_points(pt, scr, npt, 2, row);
        n -= 2;
    }
    va_points(pt, scr, npt, n, row);
    return 1;
}

/* -------------------------------------------------------------- pictures */
void va_init(const struct va_anim *a)
{
    int i;
    A = *a;
    stride = A.planes * 40;
    s_pal = A.pal;
    s_pts = A.pts;
    s_edges = A.edges;
    s_moves = A.moves;
    for (i = 0; i < 256; i++) {
        row[i] = i * stride;
        speed[i] = ((s8)i * 64 + ((s8)i < 0 ? -(A.fields >> 1) : A.fields >> 1)) / A.fields;
    }
    nedge = npt = 0;
    key = 0;
    sub = at = 0;
    n_drawn = n_ready = n_shown = 0;
    started = 0;
    next_key();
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

int va_frame(void)
{
    int b = n_drawn % 3, i;
    u16 *end = list;
    u32 t;
    if (!n_drawn) {
        t = 0;
    } else {
        s32 ahead = k_frames - base + 2;
        t = t_last + step;
        if (started && (s32)t < ahead - 1)
            t = ahead;                      /* too slow: leave some out */
    }
    t_last = t;
    if (!advance(t))
        return 0;
    if (nedge)
        end = va_edges(edge, nedge, scr, list);
    /* the last picture is filled and this buffer cleared */
    while (q_busy)
        ;
    INTENA = INTF_BLIT;
    k_wait_blitter();
    va_colours(b, pal);
    BLTAFWM = 0xffff;
    BLTALWM = 0xffff;
    BLTADAT = 0x8000;
    BLTBDAT = 0xffff;
    BLTCMOD = stride;
    BLTDMOD = stride;
    BLTAPT = 0;
    va_lines(list, end, va_buf[b]);
    INTREQ = INTF_BLIT;
    INTREQ = INTF_BLIT;
    for (i = 0; i < 4; i++)
        used[b][i] = now[i];
    if (n_drawn == 1) {
        /* two pictures are ready: go */
        base = t_due[0] = k_frames + 1;
        started = 1;
    }
    t_due[b] = base + t;
    put_rects(now, va_buf[b], 1, -1);
    put()->ready = n_drawn;
    q_head++;
    /* clear the next buffer once its picture is off the screen */
    n_drawn++;
    b = n_drawn % 3;
    if (n_drawn >= 3)
        put_rects(used[b], va_buf[b], 0, n_drawn - 2);
    INTENA = INTF_SETCLR | INTF_BLIT;
    k_set_ipl(3);
    kick();
    k_set_ipl(0);
    return 1;
}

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
