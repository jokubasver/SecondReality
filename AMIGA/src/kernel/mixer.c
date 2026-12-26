/*
 * More voices than Paula has: where the music stream says so, a channel
 * does not play a sample but loops over a small buffer (its ring), into
 * which the CPU puts one or two voices.
 *
 * Everything is worked out by the converter (tools/ringmix.py; its plan()
 * does the same as this file, sample by sample).  The music interrupt
 * reads the stream one tick ahead, so the voices of a tick are written
 * while the one before is playing.  The tick timer and Paula run from the
 * same clock: the number of samples Paula plays in a tick is known, and no
 * audio interrupts are needed to stay in step.
 *
 * The mixing itself runs at interrupt level 2, so that display, blitter and
 * music interrupts come through.
 */
#include "kernel_int.h"

struct mixv {                       /* layout used by mixasm.S */
    const u8 *base;
    u32 pos;
    u32 step;
    const s8 *tab;
};
void mix_copy(u8 *out, int n, struct mixv *v);
void mix_set1(u8 *out, int n, struct mixv *v);
void mix_add1(u8 *out, int n, struct mixv *v);
void mix_sets(u8 *out, int n, struct mixv *v);
void mix_adds(u8 *out, int n, struct mixv *v);
void mix_setf(u8 *out, int n, struct mixv *v);
void mix_addf(u8 *out, int n, struct mixv *v);
void mix_pair(u8 *out, int n, struct mixv *v, const u8 *lead);
void mix_two(u8 *out, int n, const u8 *a, const u8 *b);

struct voice {
    u8 on;
    u8 q;                           /* volume 0..32; 128: at half the rate
                                     * when added to another voice */
    u16 step;                       /* 4.12 */
    const u8 *smp;                  /* sample start */
    u32 end;                        /* bytes: loop end or sample end */
    u32 ll;                         /* loop length in bytes, 0 = one-shot */
    u32 ipos;                       /* integer position (bytes from smp) */
    u16 frac;
};
#define NV 8                        /* 2 for each channel */
static struct voice mv[NV], pend[NV];
static volatile u8 pflags[NV];      /* what is new in pend */
#define P_TRIG 1
#define P_STEP 2
#define P_VOL 4
#define P_STOP 8

static struct {
    u8 on;
    u16 wr;                         /* where the next tick's samples go */
    u32 rem;                        /* Paula clocks into the current sample */
} ring[4];
static volatile u16 jpos[4], jlen[4];   /* the samples to write now */
volatile u8 k_mixing;
#define RINGBUF(c) ((u8 *)(RING_BUF + (c) * RING_SIZE))

static s8 voltab[33][256];
static s8 (*vt)[256] = voltab;      /* the table in use (a fast RAM copy) */
static u8 *fbuf;                    /* fast RAM mixing buffer, 0 = mix into chip */

#if defined(FPSSTAT) || defined(DEBUG)
volatile u32 k_mix_lines;           /* raster lines spent mixing */
#endif

/* pool: 0x2600 bytes of fast memory for the table and a mixing buffer
 * (0: back to chip RAM) */
void k_mix_fast(u8 *pool)
{
    if (!pool) {
        vt = voltab;
        fbuf = 0;
        return;
    }
    memcpy(pool, voltab, sizeof(voltab));
    vt = (s8 (*)[256])pool;
    fbuf = pool + 0x2100;
}

void k_mix_init(void)
{
    int q, u;
    for (q = 0; q <= 32; q++)
        for (u = 0; u < 256; u++)
            voltab[q][u] = ((((s8)u & ~1) * 2 + 1) * q + 31) >> 6;
    /* level 2 is only requested by k_ring_tick (and the keyboard) */
    CIAA_ICR = 0x7f;
    (void)CIAA_ICR;
    INTREQ = INTF_PORTS;
    INTENA = INTF_SETCLR | INTF_PORTS;
}

/* --------------------------------------------- called from the music tick */
void k_mix_trigger(int v, const u8 *smp, u32 lenb, u32 lbb, u32 llb, u32 offb)
{
    struct voice *p = &pend[v];
    p->smp = smp;
    p->ll = llb;
    p->end = llb ? lbb + llb : lenb;
    p->ipos = offb;
    pflags[v] = (pflags[v] & ~P_STOP) | P_TRIG;
}

void k_mix_step(int v, u16 step)
{
    pend[v].step = step;
    pflags[v] |= P_STEP;
}

void k_mix_volume(int v, u8 q)
{
    pend[v].q = q;
    pflags[v] |= P_VOL;
}

void k_mix_stop(int v)
{
    pflags[v] = (pflags[v] & ~P_TRIG) | P_STOP;
}

/* From the next tick on the channel plays its ring: returns the address to
 * start at, *len the words up to the ring's end. */
u8 *k_ring_start(int c, u16 *len)
{
    u16 w = (ring[c].wr + 1) & ~1;
    if (w > RING_SIZE - 64) w = 0;
    ring[c].wr = w;
    ring[c].rem = 0;
    ring[c].on = 1;
    jlen[c] = 0;
    *len = (RING_SIZE - w) >> 1;
    return RINGBUF(c) + w;
}

void k_ring_stop(int c)
{
    ring[c].on = 0;
    jlen[c] = 0;
    k_mix_stop(c * 2);
    k_mix_stop(c * 2 + 1);
}

int k_ring_on(int c) { return ring[c].on; }

/* one more tick (clocks: its length) has been read from the stream; the
 * number of samples is always even */
void k_ring_tick(u32 clocks, const u16 *per)
{
    int c, any = 0;
    for (c = 0; c < 4; c++) {
        u32 r;
        u16 n;
        if (!ring[c].on) continue;
        r = ring[c].rem + clocks;
        __asm__("divu.w %1,%0" : "+d"(r) : "d"((u16)(per[c] * 2)));
        n = (u16)r * 2;
        ring[c].rem = r >> 16;
        if (!jlen[c]) jpos[c] = ring[c].wr;
        jlen[c] += n;
        ring[c].wr = (ring[c].wr + n) & (RING_SIZE - 1);
        any = 1;
    }
    if (any)
        INTREQ = INTF_SETCLR | INTF_PORTS;
}

/* ------------------------------------------------------------- mixing */
/* takes over the changes for channel c */
static __attribute__((noinline)) void take_pending(int c)
{
    int v;
    for (v = c * 2; v < c * 2 + 2; v++) {
        u8 f = pflags[v];
        struct voice *m = &mv[v], *p = &pend[v];
        if (!f) continue;
        pflags[v] = 0;
        if (f & P_STEP) m->step = p->step;
        if (f & P_VOL) m->q = p->q;
        if (f & P_STOP) m->on = 0;
        if (f & P_TRIG) {
            m->smp = p->smp; m->end = p->end; m->ll = p->ll;
            m->ipos = p->ipos; m->frac = 0;
            m->on = m->ipos < m->end;
        }
        /* a voice that is only copied: words */
        if (m->step == 0x1000) {
            m->ipos &= ~1;
            m->frac = 0;
        }
    }
}

static __attribute__((noinline)) void wrap(struct voice *m)
{
    if (m->ipos < m->end) return;
    if (m->ll)
        do m->ipos -= m->ll; while (m->ipos >= m->end);
    else
        m->on = 0;
}

/* n samples of voice m to out; the first voice is written (and silence
 * after its end), the second added */
static __attribute__((noinline)) void run(struct voice *m, u8 *out, int n, int add)
{
    struct mixv x;
    x.tab = vt[m->q & 63];
    x.step = (u32)(m->step & 0xfff) << 20 | m->step >> 12;
    while (n > 0 && m->on) {
        u32 left = m->end - m->ipos;
        int seg = n;
        x.base = m->smp + m->ipos;
        if (m->step == 0x1000) {
            if (seg > left) seg = left;
            if (add) mix_add1(out, seg, &x);
            else if (m->q == 32) mix_copy(out, seg, &x);
            else mix_set1(out, seg, &x);
            m->ipos += seg;
        } else {
            if ((mulu16(seg, m->step) >> 12) + 2 > left) {
                u32 s = (u32)m->step << 4, k = ((left << 16) - m->frac + s - 1) / s;
                if (k < seg) seg = k;
            }
            x.pos = (u32)m->frac << 16;
            if (m->step < 0x1000) {
                if (add) mix_adds(out, seg, &x);
                else mix_sets(out, seg, &x);
            } else if (add) mix_addf(out, seg, &x);
            else mix_setf(out, seg, &x);
            m->ipos += x.pos & 0xffff;
            m->frac = x.pos >> 16;
        }
        wrap(m);
        out += seg;
        n -= seg;
    }
    if (n > 0 && !add)
        memset(out, 0, n);
}

/* Both voices at once, where that can be done: a at the ring's rate and
 * full volume, b likewise or at half the rate.  Returns the number of
 * samples written; at least one of the voices has ended if that is not n. */
static __attribute__((noinline)) int run2(struct voice *a, struct voice *b, u8 *out, int n)
{
    int k = 0;
    struct mixv x;
    u16 st = b->step;
    if (a->step != 0x1000 || a->q != 32 || !(b->q & 128 || (st == 0x1000 && b->q == 32)))
        return 0;
    x.tab = vt[b->q & 63];
    x.step = (u32)(st << 1 & 0xfff) << 20 | st >> 11;
    while (n > 0 && a->on && b->on) {
        const u8 *lead = a->smp + a->ipos;
        u32 left = a->end - a->ipos, s;
        int seg = n;
        if (seg > left) seg = left;
        left = b->end - b->ipos;
        if (b->q & 128) {
            if ((mulu16(seg, st) >> 12) + 2 > left) {
                s = (u32)st << 5;
                left = ((left << 16) - b->frac + s - 1) / s * 2;
                if (seg > left) seg = left;
            }
            x.base = b->smp + b->ipos;
            x.pos = (u32)b->frac << 16;
            mix_pair(out, seg, &x, lead);
            s = (mulu16(seg, st) << 4) + b->frac;
            b->ipos += s >> 16;
            b->frac = s;
        } else {
            if (seg > left) seg = left;
            mix_two(out, seg, lead, b->smp + b->ipos);
            b->ipos += seg;
        }
        a->ipos += seg;
        wrap(a);
        wrap(b);
        out += seg;
        n -= seg;
        k += seg;
    }
    return k;
}

/* level 2: writes the samples of the next tick */
void k_mix_run(void)
{
    int c;
#if defined(FPSSTAT) || defined(DEBUG)
    int l0 = (*(volatile u32 *)0xdff004 >> 8) & 0x1ff, l1;
#endif
    k_mixing = 1;
    for (c = 0; c < 4; c++) {
        u16 n, p;
        if (!jlen[c]) continue;
        k_set_ipl(6);
        n = jlen[c];
        p = jpos[c];
        jlen[c] = 0;
        take_pending(c);
        k_set_ipl(2);
        if (n > RING_SIZE) n = RING_SIZE;
        while (n) {
            struct voice *a = &mv[c * 2], *b;
            u16 seg = RING_SIZE - p;
            u8 *dst = RINGBUF(c) + p, *out = fbuf ? fbuf + (p & 3) : dst;
            if (seg > n) seg = n;
            int k = 0;
            /* (the voice that is copied first) */
            if (a[1].on && a[1].step == 0x1000 && a[1].q == 32 && !(a->step == 0x1000 && a->q == 32)) b = a++;
            else b = a + 1;
            if (a->on && b->on) k = run2(a, b, out, seg);
            if (k < seg) {
                if (a->on) {
                    run(a, out + k, seg - k, 0);
                    if (b->on) run(b, out + k, seg - k, 1);
                } else run(b, out + k, seg - k, 0);
            }
            if (fbuf) memcpy(dst, out, seg);
            p = (p + seg) & (RING_SIZE - 1);
            n -= seg;
        }
    }
    k_mixing = 0;
#if defined(FPSSTAT) || defined(DEBUG)
    l1 = (*(volatile u32 *)0xdff004 >> 8) & 0x1ff;
    k_mix_lines += l1 >= l0 ? l1 - l0 : l1 + 313 - l0;
#endif
}

void k_mix_reset(void)
{
    int c;
    for (c = 0; c < 4; c++) {
        k_ring_stop(c);
        ring[c].wr = 0;
    }
}
