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
 *   pal     n << 4 | fields - 1 << 1 | step - 1, n * { index << 4 | r,
 *           g << 4 | b }, per plane { first word, words, first row, rows }
 *           (area with dots); fields to the next key frame; step = screen
 *           refreshes between pictures on a plain A500
 *   edges   n (255: + the next byte), n * way down the list to the next edge
 *           that ends (0 = 255 more; the last edge takes its place),
 *           { planes << 4 | n, n * { point, point } } new edges, 0
 *   pts     points in use, n0, n1, (n0 + n1) * { number, x, y, way } new
 *           points (x + 256 for the last n1); way as below, against the new
 *           point before
 *   moves   per point in use the way to the next key frame: change against
 *           the last one, x << 4 | y, or 0x88, x + 128, y + 128
 */
#include "vecplay.h"

#define MAXPT 256
#define MAXEDGE 512

struct va_pt { u32 pos, speed; };           /* see vecasm.S */
struct va_edge { s16 a, b, planes; };       /* points as byte offsets */
struct va_tab { u32 speed_x[256], speed_y[256]; u16 change[256]; };
struct va_scr { u16 row[256]; u32 column[320]; };

void va_points(struct va_pt *p, int n, int adv);
const u8 *va_moves(const u8 *s, struct va_pt *p, u16 *way, int n, const struct va_tab *t);
u16 *va_edges(const struct va_edge *e, int n, const struct va_pt *p, u16 *list, const struct va_scr *t);
void va_lines(const u16 *list, const u16 *end, u8 *planes);
void va_draw(const struct va_edge *e, int n, const struct va_pt *p, u8 *planes, const struct va_scr *t);

u8 *va_buf[3];
u32 *va_cop[3];
void (*va_colours)(int b, const u16 *pal);

static struct va_anim A;
static const u8 *s_pal, *s_pts, *s_edges, *s_moves;
static struct va_pt pt[MAXPT + 3];
static u16 way[MAXPT];                      /* to the next key frame */
static struct va_edge edge[MAXEDGE];
static u16 list[MAXEDGE * 8];
static struct va_tab *tabs[8], *tab;        /* by fields between key frames */
static struct va_scr scr;
static u16 pal[16];
static int nedge, npt, key, sub, step, fields, stride;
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

/* ------------------------------------------------------------ key frames */
static void next_key(void)
{
    int n, i, k, w;
    const u8 *s;
    struct va_edge *e;
    /* colours, areas */
    s = s_pal;
    n = *s >> 4;
    step = (*s & 1) + 1;
    fields = (*s++ >> 1 & 7) + 1;
    tab = tabs[fields - 1];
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
    /* edges */
    s = s_edges;
    n = *s++;
    if (n == 255)
        n += *s++;
    e = edge + nedge;
    {
        struct va_edge *last = e;
        while (n--) {
            while (*s == 0) {
                e -= 255;
                s++;
            }
            e -= *s++;
            *e = *--last;
        }
        e = last;
    }
    while ((k = *s++) != 0) {
        n = k & 15;
        k >>= 4;
        while (n--) {
            e->a = s[0] << 3;
            e->b = s[1] << 3;
            e->planes = k;
            e++;
            s += 2;
        }
    }
    nedge = e - edge;
    s_edges = s;
    /* new points */
    s = s_pts;
    npt = s[0];
    n = s[1];
    k = s[2];
    s += 3;
    w = 0x8080;
    for (i = 0; ; n = k, k = 0, i = 256) {
        while (n--) {
            struct va_pt *p = &pt[s[0]];
            u16 *q = &way[s[0]];
            p->pos = ((u32)(i + s[1]) << 23 | s[2] << 8) + 0x00400080;
            if (s[3] == 0x88) {
                w = s[4] << 8 | s[5];
                s += 2;
            } else {
                w += tab->change[s[3]];
            }
            *q = w;
            p->speed = tab->speed_x[(w >> 8) & 255] + tab->speed_y[w & 255];
            s += 4;
        }
        if (i) break;
    }
    s_pts = s;
    /* where they go */
    if (npt)
        s_moves = va_moves(s_moves, pt, way, npt, tab);
}

static void move(int n)
{
    if (!npt)
        return;
    for (; n > 2; n -= 2)
        va_points(pt, npt, 2);
    if (n)
        va_points(pt, npt, n);
}

/* moves the points on to field f of the animation; 0 = over */
static int advance(u32 f)
{
    int n = f - at;
    at = f;
    while (n >= fields - sub) {
        move(fields - sub);
        n -= fields - sub;
        if (++key >= A.keys - 1)
            return 0;
        next_key();
        sub = 0;
    }
    move(n);
    sub += n;
    return 1;
}

/* -------------------------------------------------------------- pictures */
void va_init(const struct va_anim *a)
{
    int i, f;
    A = *a;
    stride = A.planes * 40;
    s_pal = A.pal;
    s_pts = A.pts;
    s_edges = A.edges;
    s_moves = A.moves;
    for (f = 1; f <= 8; f++) {
        if (!(A.durations >> (f - 1) & 1) && f > 1) continue;
        tab = tabs[f - 1] = k_alloc(sizeof(*tab));
        for (i = 0; i < 256; i++) {
            int v = i - 128, r = v < 0 ? -(f >> 1) : f >> 1;
            tab->speed_x[i] = (u32)((v * 128 + r) / f) << 16;
            tab->speed_y[i] = (v * 256 + r) / f;
            tab->change[i] = ((s8)i >> 4) * 256 + ((s8)(i << 4) >> 4);
        }
    }
    for (i = 0; i < 256; i++)
        scr.row[i] = i * stride;
    for (i = 0; i < 320; i++)
        scr.column[i] = (u32)((i & 15) << 12 | 0x0b4a) << 16 | (i >> 4) * 2;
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

/* the field the next picture is for, step fields after the last one */
static u32 next_field(int step)
{
    u32 t = 0;
    if (n_drawn) {
        s32 ahead = k_frames - base + 2;
        t = t_last + step;
        if (started && (s32)t < ahead - 1)
            t = ahead;                      /* too slow: leave some out */
    }
    return t_last = t;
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

/* until the last picture is filled and the next buffer cleared */
static void wait_queue(void)
{
    while (q_busy)
        ;
    INTENA = INTF_BLIT;
    k_wait_blitter();
}

#ifdef VAPROF
/* per picture: field, points, edges, lines of the screen for each step */
#define PROFN 700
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
    int b = n_drawn % 3, i, ahead;
    u16 *end = list;
    k_free_old();
    prof_mark(0);
    if (!advance(next_field(step)))
        return 0;
    prof_mark(1);
    /* while the last picture is still being filled the CPU can prepare the
     * lines; else it does so between them */
    ahead = nedge && q_busy;
    if (ahead)
        end = va_edges(edge, nedge, pt, list, &scr);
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
    if (ahead)
        va_lines(list, end, va_buf[b]);
    else
        va_draw(edge, nedge, pt, va_buf[b], &scr);
    prof_mark(4);
#ifdef VAPROF
    if (n_drawn < PROFN) {
        prof[n_drawn * 8 + 5] = t_last;
        prof[n_drawn * 8 + 6] = npt;
        prof[n_drawn * 8 + 7] = nedge | step << 12;
    }
#endif
    for (i = 0; i < 4; i++)
        used[b][i] = now[i];
    finish(1);
    return 1;
}

u32 va_next(void) { return next_field(1); }

int va_picture(int x, int w, int y, int h)
{
    int b = n_drawn % 3, i;
    wait_queue();
    for (i = 0; i < 4; i++) {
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
