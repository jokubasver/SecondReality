/*
 * Blits in the background and three pictures: the blitter's interrupt starts
 * the next blit, so the CPU can work on the next picture meanwhile.
 *
 * Picture n is drawn into screen n % 3.  bq_ready(n) in the queue hands it to
 * the copper; a blit with after = n waits until picture n is on the screen
 * (so that the one before it is not seen any more).
 */
#ifndef BLITQ_H
#define BLITQ_H
#include "kernel.h"

struct blit {
    u16 con0, con1, mask, c;
    u32 a, b, d;
    u16 amod, bmod, dmod, size;
    u32 *cop;                           /* instead of a blit: a picture is ready */
    s16 n, after;
};
#define NBLIT 32
static struct blit *bq_q[NBLIT];
static volatile u16 bq_head, bq_tail;
static volatile u8 bq_busy, bq_stalled, bq_late;
static volatile s16 bq_set, bq_shown;   /* pictures handed to the copper, on the screen */

static void bq_next(void)
{
    while (bq_head != bq_tail) {
        struct blit *b = bq_q[bq_tail & (NBLIT - 1)];
        if (b->after > bq_shown) {
            bq_stalled = 1;
            return;
        }
        bq_tail++;
        if (b->cop) {
            /* in a blank that has begun the copper has the old list */
            bq_late = (INTREQR & INTF_VERTB) != 0;
            k_set_copper(b->cop);
            bq_set = b->n;
            continue;
        }
        BLTCON0 = b->con0;
        BLTCON1 = b->con1;
        BLTAFWM = b->mask;
        BLTALWM = b->mask;
        BLTCDAT = b->c;
        BLTAPT = b->a;
        BLTBPT = b->b;
        BLTDPT = b->d;
        BLTAMOD = b->amod;
        BLTBMOD = b->bmod;
        BLTDMOD = b->dmod;
        BLTSIZE = b->size;
        return;
    }
    bq_busy = 0;
}

static void bq_done(void)
{
    if (bq_busy && !bq_stalled && k_blit_ended())
        bq_next();
}

static void bq_vbl(void)
{
    if (bq_late) {
        bq_late = 0;
    } else if (bq_shown != bq_set) {
#ifdef FPSSTAT
        static u32 last;
        k_stat(k_frames - last);
        last = k_frames;
#endif
        bq_shown = bq_set;
        if (bq_stalled) {
            bq_stalled = 0;
            bq_next();
            return;
        }
    }
    /* (should the end of a blit ever be missed) */
    if (bq_busy && !bq_stalled && !(DMACONR & DMAF_BLTDONE) && !(INTREQR & INTF_BLIT))
        bq_next();
}

static void bq_start(void)
{
    bq_set = bq_shown = -1;
    bq_head = bq_tail = bq_busy = bq_stalled = bq_late = 0;
    k_blit_hook = bq_done;
    k_vbl_hook = bq_vbl;
}

/* until everything is done; then the blitter can be used without the queue */
static void bq_wait(void)
{
    while (bq_busy)
        ;
    INTENA = INTF_BLIT;
    k_wait_blitter();
}

static void bq_stop(void)
{
    bq_wait();
    k_vbl_hook = 0;
    k_blit_hook = 0;
}

static inline void bq_put(struct blit *b)
{
    bq_q[bq_head++ & (NBLIT - 1)] = b;
}

/* starts what was put into the queue */
static void bq_go(void)
{
    INTREQ = INTF_BLIT;
    INTREQ = INTF_BLIT;
    INTENA = INTF_SETCLR | INTF_BLIT;
    k_set_ipl(3);
    if (!bq_busy) {
        bq_busy = 1;
        bq_stalled = 0;
        bq_next();
    }
    k_set_ipl(0);
}

/* Areas between outlines (see valine.h) and clearing them again: rows y to
 * y + h - 1, words x to x + w - 1 of a plane with stride bytes per row */
struct rect { s16 x, w, y, h; };

static void bq_area(struct blit *fill, struct blit *clear, u32 plane, int stride, const struct rect *r)
{
    u32 a = plane + mulu16(r->y, stride) + r->x * 2;
    fill->con0 = 0x09f0;
    fill->con1 = 0x0012;                /* exclusive fill, backwards */
    clear->con0 = 0x0100;
    clear->con1 = 0;
    fill->mask = clear->mask = 0xffff;
    fill->cop = clear->cop = 0;
    fill->after = -32768;
    clear->d = a;
    clear->dmod = fill->amod = fill->dmod = stride - 2 * r->w;
    clear->size = fill->size = r->h << 6 | r->w;
    fill->a = fill->d = a + mulu16(r->h - 1, stride) + r->w * 2 - 2;
}

#endif
