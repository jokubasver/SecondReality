/*
 * Second Reality Amiga - kernel core: interrupts, memory, files, parts.
 */
#include "kernel_int.h"
#ifndef FPSN
#define FPSN 100                /* frame counter overlay: updates per sample */
#endif
unsigned int unlz_asm(const void *packed, void *dest);
#define unlz unlz_asm

volatile u32 k_frames;
volatile u32 k_dbg_phase, k_dbg_val;
#ifdef DEBUG
#ifdef DEBUG_OVERLAY
static volatile int dbg_overlay = 1;
#else
static volatile int dbg_overlay = 0;
#endif
#define PHASE(x) (k_dbg_phase = (x))
#else
#define PHASE(x)
#endif
void (*volatile k_vbl_hook)(void);
void (*volatile k_copper_hook)(void);
void (*volatile k_blit_hook)(void);
u8 k_msg[4][64];

/* patched by the disk builder (tools/mkdisk.py) */
struct dir_entry k_dir[DIR_MAX] __attribute__((section(".data.dir"))) = { { 0xee } };

/* ------------------------------------------------------------- interrupts */
static volatile int slow_busy, slow_wanted;

void *k_whd_resload __attribute__((section(".data"))) = 0;
u8 k_whd_quitkey __attribute__((section(".data"))) = 0;
void k_whd_quit(void);

/* the low priority work of the vertical blank: everything interrupts it */
static void slow(void)
{
    slow_busy = 1;
    k_set_ipl(1);
    k_music_slow();
    k_loader_step();
    slow_busy = 0;
}

void k_level2(void)
{
    u8 icr = CIAA_ICR;
    INTREQ = INTF_PORTS;
    INTREQ = INTF_PORTS;
    if ((icr & 8) && k_whd_resload) {
        /* keyboard: acknowledge, quit to WHDLoad on the quit key */
        u8 k = ~CIAA_SDR;
        u16 l;
        k = (k >> 1) | (k << 7);
        CIAA_CRA |= 0x40;
        l = VHPOSR >> 8;
        while ((u8)((VHPOSR >> 8) - l) < 3)
            ;
        CIAA_CRA &= ~0x40;
        if (k == k_whd_quitkey)
            k_whd_quit();
    }
    k_mix_run();
    if (slow_wanted && !slow_busy) {
        /* the vertical blank came while this was mixing */
        slow_wanted = 0;
        slow();
        k_set_ipl(2);
    }
}

void k_level3(void)
{
    u16 r = INTREQR;
    if (r & INTF_COPER) {
        INTREQ = INTF_COPER;
        INTREQ = INTF_COPER;
        if (k_copper_hook)
            k_copper_hook();
    }
    if (r & INTF_BLIT) {
        INTREQ = INTF_BLIT;
        INTREQ = INTF_BLIT;
        if (k_blit_hook)
            k_blit_hook();
    }
    if (r & INTF_VERTB) {
        INTREQ = INTF_VERTB;
        INTREQ = INTF_VERTB;
        k_frames++;
#ifdef SCENES
        k_scene_time();
#endif
        if (k_vbl_hook)
            k_vbl_hook();
#ifdef DEBUG
        if (dbg_overlay) {
            extern u32 k_loader_debug(void);
            extern void k_debug_status(u32, u32, u32, u32);
            k_debug_status(k_frames, k_loader_debug(), k_dbg_phase, k_dbg_val);
        }
#endif
        if (k_mixing) {
            slow_wanted = 1;           /* (would hold the mixer up: after it) */
        } else if (!slow_busy) {
            slow();
            k_set_ipl(3);
        }
    }
}

u32 k_lev6_frame;
#ifdef DEBUG
/* watchdog: called from level 6 with the interrupted frame */
static u32 wd_last_frames, wd_ticks;
#endif
void k_level6(void)
{
    u8 icr = CIAB_ICR;
#ifdef DEBUG
    if (k_frames != wd_last_frames) {
        wd_last_frames = k_frames;
        wd_ticks = 0;
    } else if (++wd_ticks > 260) {
        extern void k_panic(u32 vec, u32 *regs, u16 *frame);
        static u32 r[16];
        r[0] = INTENAR; r[1] = INTREQR; r[2] = DMACONR; r[3] = k_dbg_phase;
        r[4] = slow_busy;
        k_panic(0xcc, r, (u16 *)k_lev6_frame);
    }
#endif
    if (icr & 1)
        k_music_tick();
    if (icr & 2)
        k_music_dma();
    INTREQ = INTF_EXTER;
    INTREQ = INTF_EXTER;
}

/* ---------------------------------------------------------------- timing */
static u32 last_wait;

static void trim_check(void);

#ifdef FPSSTAT
/* the log: words at 0x100 (vectors nobody uses): entries, then for every
 * FPSN pictures the time (frames), the part and the frames they took, and
 * the lines (313 per frame) on average until the part waited */
#define FPSLOG ((volatile u16 *)0x100)
/* a picture took d fields */
static u32 busy;
void k_stat(int d)
{
    extern int k_memstat_part;
    {
        static u16 nw, fr, sw, at;
        nw++; fr += d; if (d >= 2) sw++;
        if (nw >= FPSN) {
#ifdef DEBUG
            extern volatile u32 k_dbg_val;
            k_dbg_val = ((u32)sw << 16) | fr;
#endif
            if (at < 375) {
                FPSLOG[2 + at++] = k_frames;
                FPSLOG[2 + at++] = k_memstat_part << 11 | (fr > 2047 ? 2047 : fr);
#ifdef MIXSTAT
                {   /* raster lines spent mixing per frame, instead */
                    extern volatile u32 k_mix_lines;
                    static u32 ml, mf;
                    FPSLOG[2 + at++] = (k_mix_lines - ml) / (k_frames - mf);
                    ml = k_mix_lines; mf = k_frames;
                }
#else
                FPSLOG[2 + at++] = busy / FPSN;
#endif
                FPSLOG[0] = at / 3;
            }
            nw = fr = sw = 0;
            busy = 0;
        }
    }
}
#endif

int k_waitvbl(void)
{
    u32 f = k_frames;
    int d;
#ifdef FPSSTAT
    busy += (f - last_wait) * 313 + ((*(volatile u32 *)0xdff004 >> 8) & 0x1ff);
#endif
    while (k_frames == f)
        ;
    k_free_old();
    d = k_frames - last_wait;
    last_wait = k_frames;
#ifdef FPSSTAT
    k_stat(d);
#endif
    return d < 1 ? 1 : d;
}

void k_waitline(int y)
{
    /* at or past line y (an exact match can be missed every frame when an
     * interrupt runs over that line) */
    for (;;) {
        u32 v = (*(volatile u32 *)0xdff004) >> 8;
        if ((int)(v & 0x1ff) >= y)
            return;
    }
}

int k_exit(void)
{
#ifdef DEBUG
    return !(CIAA_PRA & 0x40);
#else
    return 0;
#endif
}

void k_debug_color(u16 c) { COLOR(0) = c; }

static u32 rnd_state = 0x12345678;
u32 k_random(void)
{
    rnd_state = rnd_state * 1103515245u + 12345u;
    return rnd_state >> 8;
}

/* --------------------------------------------------------------- display */
u32 k_empty_copper[] = {
    CMOVE(R_BPLCON0, 0x0200),
    CMOVE(R_COLOR00, 0x000),
    CEND, CEND
};

static void preload_kick(void);
static volatile int old_pending, old_hold, old_unseen;
static u32 unseen_since;
const void *cur_copper = k_empty_copper;

/* A part can keep using the previous part's memory (e.g. its picture)
 * until it calls k_release_old(). */
void k_hold_old(void) { old_hold = 1; }
void k_release_old(void)
{
    old_hold = 0;
    if (old_pending) {
        k_waitvbl();
        k_mem_free_tag(MEM_OLD);
        old_pending = 0;
        preload_kick();
    }
}

void k_set_copper(const void *list)
{
    cur_copper = list;
    COP1LC = (u32)SCENE(list);
    DMACON = DMAF_SETCLR | DMAF_RASTER;    /* k_blank switches it off */
    if (old_pending && !old_hold) {
        if (k_get_sr() & 0x700) {
            /* from an interrupt: the main program does the rest (k_free_old) */
            if (!old_unseen) unseen_since = k_frames;
            old_unseen = 1;
            return;
        }
        /* the previous part's display stays up until now */
        k_waitvbl();
        k_mem_free_tag(MEM_OLD);
        old_pending = 0;
        preload_kick();
    }
}

/* frees the previous part's memory if an interrupt took its display away,
 * and that of the samples the music is done with */
void k_free_old(void)
{
    trim_check();
    if (old_unseen && k_frames != unseen_since) {
        old_unseen = 0;
        k_mem_free_tag(MEM_OLD);
        old_pending = 0;
        preload_kick();
    }
}

void k_blank(void)
{
    k_set_copper(k_empty_copper);
    k_waitvbl();
    DMACON = DMAF_RASTER | DMAF_SPRITE;
    COLOR(0) = 0;
}

void k_wait_blitter(void)
{
    (void)DMACONR;
    if (DMACONR & DMAF_BLTDONE) {
        /* the CPU only waits: the blitter gets every bus cycle meanwhile
         * (its code and polling in chip RAM would slow it down) */
        DMACON = DMAF_SETCLR | DMAF_BLITHOG;
        while (DMACONR & DMAF_BLTDONE)
            ;
        DMACON = DMAF_BLITHOG;
    }
}

/* The request can come a little before the busy flag goes off: a fast CPU
 * gets here in between.  Still busy after that, the request was an old one
 * (of a blit the CPU did itself) and the blitter works on the next blit. */
int k_blit_ended(void)
{
    int i;
    for (i = 0; i < 12; i++)
        if (!(DMACONR & DMAF_BLTDONE))
            return 1;
    return 0;
}

/* ---------------------------------------------------------------- memory */
#define MAXBLK 96
static struct { u32 start, end; int tag; } blk[MAXBLK];
static int nblk;

void k_mem_init(void) { nblk = 0; }

static u32 find_gap(u32 size)
{
    u32 pos = FREE_START;
    int i;
    for (i = 0; i <= nblk; i++) {
        u32 lim = i < nblk ? blk[i].start : CHIP_END;
        if (lim >= pos && lim - pos >= size)
            return pos;
        if (i < nblk && blk[i].end > pos)
            pos = (blk[i].end + 7) & ~7u;
    }
    return 0;
}

/* highest gap that fits (part images go to the top of memory so that
 * the buffers of the part before, at the bottom, free one big area) */
static u32 find_gap_high(u32 size)
{
    u32 pos = FREE_START, best = 0;
    int i;
    for (i = 0; i <= nblk; i++) {
        u32 lim = i < nblk ? blk[i].start : CHIP_END;
        if (lim >= pos && lim - pos >= size)
            best = (lim - size) & ~7u;
        if (i < nblk && blk[i].end > pos)
            pos = (blk[i].end + 7) & ~7u;
    }
    return best;
}

/* For what stays longer than a part, music and preloads: the lower or upper
 * end of a gap so that the largest area that is left, for the parts, is as
 * large as possible (else in the smallest gap).  leaving: a block that will
 * be free soon. */
static u32 leaving;

static u32 largest_with(u32 p, u32 size)
{
    u32 pos = FREE_START, best = 0, lim;
    int i, put = 0;
    for (i = 0; i <= nblk; i++) {
        lim = i < nblk ? blk[i].start : CHIP_END;
        if (i < nblk && lim == leaving)
            continue;
        if (!put && p < lim) {              /* the new block comes first */
            if (p > pos && p - pos > best) best = p - pos;
            pos = p + size;
            put = 1;
        }
        if (lim > pos && lim - pos > best) best = lim - pos;
        if (i < nblk && blk[i].end > pos) pos = (blk[i].end + 7) & ~7u;
    }
    return best;
}

static u32 find_gap_best(u32 size)
{
    u32 pos = FREE_START, best = 0, most = 0, gap = ~0u;
    int i, k;
    for (i = 0; i <= nblk; i++) {
        u32 lim = i < nblk ? blk[i].start : CHIP_END;
        if (lim >= pos && lim - pos >= size)
            for (k = 0; k < 2; k++) {
                u32 p = k ? (lim - size) & ~7u : pos, l = largest_with(p, size);
                if (!best || l > most || (l == most && lim - pos < gap)) {
                    best = p;
                    most = l;
                    gap = lim - pos;
                }
            }
        if (i < nblk && blk[i].end > pos)
            pos = (blk[i].end + 7) & ~7u;
    }
    return best;
}

static int alloc_high, no_clear;

static u32 find_place(u32 size, int tag)
{
    if (tag != MEM_PART) return find_gap_best(size);
    return alloc_high ? find_gap_high(size) : find_gap(size);
}

void *k_alloc_tag(u32 size, int tag)
{
    u32 p;
    int i, j;
    size = (size + 7) & ~7u;
    if (size == 0) size = 8;
    p = find_place(size, tag);
    if (!p && old_pending && !old_hold) {
        /* the previous part's display is still up: blank it to get its
         * memory back */
        cur_copper = k_empty_copper;
        COP1LC = (u32)SCENE(k_empty_copper);
        k_waitvbl();
        k_mem_free_tag(MEM_OLD);
        old_pending = 0;
        p = find_place(size, tag);
    }
    if (!p || nblk >= MAXBLK) {
        /* out of memory: crash screen with size, largest free block,
         * block count, phase and the block list */
        extern void k_panic(u32 vec, u32 *regs, u16 *frame);
        static u32 info[16];
        static u16 fr[80];
        int k;
        info[0] = size;
        info[1] = k_mem_free_largest();
        info[2] = nblk;
        info[3] = k_dbg_phase;
        /* blocks: start | tag << 28 in the register area, sizes below */
        for (k = 0; k < 12 && k < nblk; k++)
            info[4 + k] = blk[k].start | ((u32)blk[k].tag << 28);
        for (k = 0; k < 16 && k < nblk; k++) {
            u32 sz = blk[k].end - blk[k].start;
            fr[k * 2 + 7] = sz >> 16;
            fr[k * 2 + 8] = sz;
        }
        k_panic(0xee, info, fr);
    }
    for (i = 0; i < nblk && blk[i].start < p; i++)
        ;
    for (j = nblk; j > i; j--)
        blk[j] = blk[j - 1];
    blk[i].start = p;
    blk[i].end = p + size;
    blk[i].tag = tag;
    nblk++;
#ifdef MEMSTAT
    {
        /* lowest total free memory and largest free block, per part */
        extern u32 k_memstat[32];
        extern int k_memstat_part;
        u32 pos = FREE_START, tot = 0, big = k_mem_free_largest();
        int q;
        for (q = 0; q <= nblk; q++) {
            u32 lim = q < nblk ? blk[q].start : CHIP_END;
            if (lim > pos) tot += lim - pos;
            if (q < nblk && blk[q].end > pos) pos = (blk[q].end + 7) & ~7u;
        }
        q = k_memstat_part & 31;
        if ((tot >> 4) < (k_memstat[q] & 0xffff)) k_memstat[q] = (k_memstat[q] & 0xffff0000) | (tot >> 4);
        if ((big >> 4) < (k_memstat[q] >> 16)) k_memstat[q] = (k_memstat[q] & 0xffff) | ((big >> 4) << 16);
    }
#endif
    if (!no_clear)
        memset((void *)p, 0, size);
    return (void *)p;
}
#if defined(MEMSTAT) || defined(FPSSTAT)
u32 k_memstat[32];
int k_memstat_part;
#endif

void *k_alloc(u32 size) { return k_alloc_tag(size, MEM_PART); }

/* the same, not cleared */
void *k_alloc_raw(u32 size)
{
    void *p;
    no_clear = 1;
    p = k_alloc(size);
    no_clear = 0;
    return p;
}

/* WHDLoad with the Fast RAM option: memory for the running part's code,
 * variables and tables behind the music's pool (see slave.S), stack on top */
#define FASTPART 0x60000
#define FASTSTACK 0x2000
static u8 *fast_base, *fast_pos;

void *k_alloc_fast(u32 size)
{
    u8 *p = fast_pos;
    size = (size + 7) & ~7u;
    if (!p || size > (u32)(fast_base + FASTPART - FASTSTACK - p))
        return k_alloc(size);
    fast_pos = p + size;
    memset(p, 0, size);
    return p;
}

void k_free(void *ptr)
{
    int i;
    for (i = 0; i < nblk; i++) {
        if (blk[i].start == (u32)ptr) {
            for (; i < nblk - 1; i++)
                blk[i] = blk[i + 1];
            nblk--;
            return;
        }
    }
}

void k_mem_free_tag(int tag)
{
    int i, j = 0;
    for (i = 0; i < nblk; i++)
        if (blk[i].tag != tag)
            blk[j++] = blk[i];
    nblk = j;
}

u32 k_mem_free_largest(void)
{
    u32 pos = FREE_START, best = 0;
    int i;
    for (i = 0; i <= nblk; i++) {
        u32 lim = i < nblk ? blk[i].start : CHIP_END;
        if (lim > pos && lim - pos > best)
            best = lim - pos;
        if (i < nblk && blk[i].end > pos)
            pos = (blk[i].end + 7) & ~7u;
    }
    return best;
}

/* ----------------------------------------------------------------- files */
unsigned int k_unpack(const void *packed, void *dest) { return unlz(packed, dest); }

u32 k_file_size(int id) { return k_dir[id].size; }

#define MAXPRE 6
/* state: 0 free, 1 pending (no memory yet), 2 loading/loaded,
 * 3 waiting for the next part to be unpacked */
static struct { int id; int state; u8 *buf; volatile int done; } pre[MAXPRE];
#define STORED(d) ((d)->flags & 1)

/* WHDLoad: a file stored uncompressed can be read where it is, in the disk
 * images in expansion memory (0: it has to be loaded) */
const u8 *k_file_in_ram(int id)
{
    extern u8 *k_ramdisk;
    const struct dir_entry *d = &k_dir[id];
    return k_ramdisk && (d->flags & 1) ? k_ramdisk + (u32)(d->disk - 1) * 901120 + d->offset : 0;
}

/* an entry to use; 4: the music has the file already, but it is still being
 * loaded (k_music_play) */
static int vacant(int i)
{
    if (pre[i].state == 4 && pre[i].done)
        pre[i].state = 0;
    return pre[i].state == 0;
}

/* Starts pending preloads for which there is memory now (in order). */
static void preload_kick(void)
{
    int i;
    for (i = 0; i < MAXPRE; i++) {
        if (pre[i].state == 1) {
            const struct dir_entry *d = &k_dir[pre[i].id];
            if (!pre[i].buf) {
                if (k_mem_free_largest() < d->packed + 64)
                    return;      /* keep the order: wait for more memory */
                pre[i].buf = k_alloc_tag(d->packed, MEM_KEEP);
            }
            pre[i].state = 2;
            k_loader_queue(d->disk, d->offset, d->packed, pre[i].buf, &pre[i].done);
        }
    }
}

/* Starts loading a file's packed data in the background (as soon as
 * there is memory for it). */
void k_preload(int id)
{
    int i;
    for (i = 0; i < MAXPRE; i++) {
        if (vacant(i)) {
            pre[i].id = id;
            pre[i].state = 1;
            pre[i].done = 0;
            preload_kick();
            return;
        }
    }
}

/* Like k_preload, but the loading starts only after the next part has
 * been unpacked (so big preloads do not fragment the memory it needs). */
void k_preload_after(int id)
{
    int i;
    if (k_file_in_ram(id)) return;
    for (i = 0; i < MAXPRE; i++) {
        if (vacant(i)) {
            pre[i].id = id;
            pre[i].state = 3;
            pre[i].done = 0;
            return;
        }
    }
}

/* The same for a file that is not packed, which stays where it is loaded
 * to: that memory is taken now. */
void k_preload_reserve(int id)
{
    int i;
    for (i = 0; !vacant(i); i++)
        ;
    pre[i].id = id;
    pre[i].state = 3;
    pre[i].done = 0;
    pre[i].buf = k_alloc_tag(k_dir[id].packed, MEM_KEEP);
}

static void release_after(void)
{
    int i;
    for (i = 0; i < MAXPRE; i++)
        if (pre[i].state == 3)
            pre[i].state = 1;
    preload_kick();
}

int k_preload_done(int id)
{
    int i;
    for (i = 0; i < MAXPRE; i++)
        if (pre[i].state == 2 && pre[i].id == id)
            return pre[i].done;
    return 0;
}

static void wait_done(volatile int *done)
{
    int waited = !*done;
#ifdef DEBUG
    if (waited) dbg_overlay = 1;
#endif
    while (!*done) {
        /* show the disk request colour while waiting for a disk swap */
        if (k_loader_wanted_disk)
            ;
    }
#if defined(DEBUG) && !defined(DEBUG_OVERLAY)
    if (dbg_overlay)
        dbg_overlay = 0;
#endif
#ifndef DEBUG_OVERLAY
    if (waited) {
        k_waitvbl();
        COP1LC = (u32)SCENE(cur_copper);
    }
#endif
}

/* Loads + unpacks file 'id' into memory with 'extra' zeroed bytes after it. */
void *k_load_ex(int id, u32 extra, int tag)
{
    const struct dir_entry *d = &k_dir[id];
    u32 total = d->size + d->margin + 8;
    u8 *dst;
    int i;
    if (total < d->packed + 8) total = d->packed + 8;
    if (total < d->size + extra) total = d->size + extra;
    for (i = 0; i < MAXPRE; i++) {
        if (pre[i].state && pre[i].state != 4 && pre[i].id == id) {
            if (pre[i].state == 1 || pre[i].state == 3) {
                /* not started (no memory yet, or deferred): load it directly */
                pre[i].state = 0;
                if (pre[i].buf)
                    k_free(pre[i].buf);
                pre[i].buf = NULL;
                break;
            }
            PHASE(0x11000000 | id);
            wait_done(&pre[i].done);
            PHASE(0x12000000 | id);
            if (STORED(d) && !extra) {
                /* it can stay where it is */
                int k;
                dst = pre[i].buf;
                for (k = 0; k < nblk; k++)
                    if (blk[k].start == (u32)dst)
                        blk[k].tag = tag;
                pre[i].buf = NULL;
                pre[i].state = 0;
                return dst;
            }
            leaving = (u32)pre[i].buf;
            dst = k_alloc_tag(d->size + extra + 8, tag);
            leaving = 0;
            k_dbg_val = (u32)dst;
            PHASE(0x13000000 | id);
            if (STORED(d))
                memcpy(dst, pre[i].buf, d->packed);
            else
                unlz(pre[i].buf, dst);
            PHASE(0x14000000 | id);
            k_free(pre[i].buf);
            pre[i].buf = NULL;
            pre[i].state = 0;
            preload_kick();
            return dst;
        }
    }
    dst = k_alloc_tag(total, tag);
    {
        u8 *src = dst + ((d->size + d->margin + 8 - d->packed) & ~1u);
        volatile int done;
        if (d->size + d->margin + 8 < d->packed) src = dst;
        PHASE(0x10000000 | id);
        k_loader_queue(d->disk, d->offset, d->packed, src, &done);
        wait_done(&done);
        PHASE(0x20000000 | id);
        if (d->flags & 1)
            memmove(dst, src, d->packed);     /* stored uncompressed */
        else
            unlz(src, dst);
        if (extra)
            memset(dst + d->size, 0, total - d->size);
        PHASE(0x30000000 | id);
    }
    return dst;
}

void *k_load(int id) { return k_load_ex(id, 0, MEM_PART); }

/* ----------------------------------------------------------------- parts */
struct part_hdr {
    u32 magic;
    u32 image;
    u32 chip;           /* the image from here on must be in chip memory */
    u32 entry;
    u32 nrel;
    u32 rel[1];
};
void k_call(void (*fn)(void), void *stack);     /* start.S */

/* load the next part at the lower end of the memory (they normally go to the
 * upper end, out of the way of its buffers) */
u8 k_load_low;

void k_run_part(int id)
{
#if defined(MEMSTAT) || defined(FPSSTAT)
    {
        extern u32 k_memstat[32];
        extern int k_memstat_part;
        static int n;
#ifdef MEMSTAT
        if (!n) { int q; for (q = 0; q < 32; q++) k_memstat[q] = 0xffffffff; }
#endif
        k_memstat_part = n++;
#ifdef FPSSTAT
        /* when it started: frame, music order and row */
        k_memstat[k_memstat_part & 31] = k_frames << 16 | k_mus_order << 8 | k_mus_row;
#endif
    }
#endif
    struct part_hdr *h;
    u8 *img, *cpu;
    u32 i;
    PHASE(0x40000000 | id);
    alloc_high = !k_load_low;
    k_load_low = 0;
    h = k_load_ex(id, 0, MEM_PART);
    alloc_high = 0;
    release_after();
    img = cpu = (u8 *)&h->rel[h->nrel];
    if (fast_base && h->chip + FASTSTACK <= FASTPART) {
        /* all but the custom chips' data to fast memory */
        cpu = fast_base;
        memcpy(cpu, img, h->chip);
        fast_pos = cpu + ((h->chip + 7) & ~7u);
    }
    for (i = 0; i < h->nrel; i++) {
        u32 r = h->rel[i], *p = (u32 *)((r < h->chip ? cpu : img) + r);
        *p += (u32)(*p < h->chip ? cpu : img);
    }
    k_flush_cache();
    k_vbl_hook = NULL;
    k_copper_hook = NULL;
    PHASE(0x50000000 | id);
#ifdef SCENES
    k_scene_start(id);
#endif
    k_call((void (*)(void))(cpu + h->entry), cpu == img ? 0 : fast_base + FASTPART);
    fast_pos = 0;
    PHASE(0x5f000000 | id);
    k_vbl_hook = NULL;
    k_copper_hook = NULL;
    INTENA = INTF_COPER | INTF_BLIT;
    k_blit_hook = NULL;
    k_wait_blitter();
    /* keep the part's memory (its last copper list may still be shown)
     * until the next part sets up its own display */
    k_mem_free_tag(MEM_OLD);
    {
        int i;
        for (i = 0; i < nblk; i++)
            if (blk[i].tag == MEM_PART)
                blk[i].tag = MEM_OLD;
    }
    old_pending = 1;
    old_unseen = 0;
}

/* ----------------------------------------------------------------- music */
static void *music_bank[2];
static void *music_stream;

void *k_music_bank(int slot) { return music_bank[slot]; }

void k_music_load_bank(int slot, int file_id)
{
    PHASE(0x70000000 | file_id);
    if (music_bank[slot])
        k_free(music_bank[slot]);
    music_bank[slot] = k_load_ex(file_id, 0, MEM_KEEP);
}

/* As the song goes on, the bank in 'slot' needs less and less (the
 * converter puts the samples used last first): the rest of its memory is
 * given back (from k_waitvbl, i.e. not in an interrupt). */
static const struct music_trim *trim;
static int trim_slot;

void k_music_trims(int slot, const struct music_trim *t)
{
    trim_slot = slot;
    trim = t;
}

static void trim_check(void)
{
    int i;
    u32 p, end;
    if (!trim || !trim->order || k_mus_order < trim->order)
        return;
    while (trim[1].order && k_mus_order >= trim[1].order)
        trim++;
    p = (u32)music_bank[trim_slot];
    end = (p + trim->bytes + 7) & ~7u;
    trim++;
    if (!p)
        return;
    for (i = 0; i < nblk; i++)
        if (blk[i].start == p && blk[i].end > end) {
            blk[i].end = end;
            preload_kick();
            break;
        }
}

void k_music_free_bank(int slot)
{
    PHASE(0x71000000 | slot);
    if (trim && trim_slot == slot)
        trim = NULL;
    if (music_bank[slot])
        k_free(music_bank[slot]);
    music_bank[slot] = NULL;
}

/* A song (never packed) starts when the first tracks of the disk are there:
 * they last for a minute.  Has the player's file been loaded up to here? */
static struct { volatile int *done; u32 size; } song;

int k_music_there(u32 upto)
{
    u32 left = song.done && !*song.done ? k_loader_left(song.done) : 0;
    if (!left) song.done = 0;
    return song.size - left >= upto || !left;
}

void k_music_play(int slot, int stream_id)
{
    int i;
    k_music_stop();
    if (music_stream)
        k_free(music_stream);
    music_stream = NULL;
    song.done = 0;
    for (i = 0; i < MAXPRE; i++)
        if (pre[i].state == 2 && pre[i].id == stream_id) {
            song.size = k_dir[stream_id].packed;
            song.done = &pre[i].done;
            while (!k_music_there(8192))
                ;
            music_stream = pre[i].buf;
            pre[i].buf = NULL;
            pre[i].state = 4;
        }
    if (!music_stream && !k_file_in_ram(stream_id))
        music_stream = k_load_ex(stream_id, 0, MEM_KEEP);
    PHASE(0x60000000 | stream_id);
    k_music_start(music_bank[slot], music_stream ? music_stream : k_file_in_ram(stream_id));
    PHASE(0x61000000 | stream_id);
}

/* ------------------------------------------------------------------ main */
void demo_main(void);

void k_check_chip(void);

/* WHDLoad CUSTOM1 tooltype: anything but 0 = the music with all 8 voices
 * throughout (much more mixing); 0 or the floppy version: extra voices
 * only where the picture leaves time for them */
u32 k_whd_custom1 __attribute__((section(".data"))) = 0;   /* set before the bss is cleared */
u32 k_whd_custom2 __attribute__((section(".data"))) = 0;   /* CUSTOM2: use fast memory for the effects */
int k_music8;

void kmain(void)
{
    DMACON = 0x7fff;
    INTENA = 0x7fff;
    INTREQ = 0x7fff;
    COLOR(0) = 0;
    BPLCON0 = 0x0200;
    k_mem_init();
    k_set_copper(k_empty_copper);
    COPJMP1 = 0;
    DMACON = DMAF_SETCLR | DMAF_MASTER | DMAF_COPPER | DMAF_BLITTER | DMAF_RASTER;
    k_check_chip();
    if (k_whd_resload && k_whd_custom1)
        k_music8 = 1;
    {
        u8 *k_fast_pool(void);
        u8 *p = k_fast_pool();
        if (p && k_whd_custom2)
            fast_base = p + 0x58000;
    }
    /* audio low-pass ("LED") filter off: the power LED dims, the music
     * keeps its treble */
    CIAA_DDRA |= 0x02;
    CIAA_PRA |= 0x02;
    k_loader_init();
    k_music_init();
    {
        extern void k_eclock_init(void);
        k_eclock_init();
    }
    INTENA = INTF_SETCLR | INTF_INTEN | INTF_VERTB | INTF_EXTER;
    if (k_whd_resload) {
        CIAA_ICR = 0x88;               /* keyboard (serial port) interrupt */
        INTENA = INTF_SETCLR | INTF_PORTS;
    }
    k_set_ipl(0);
    demo_main();
    for (;;)
        ;
}

/* ----------------------------------------------------- disk swapping */
#include "kmsg.h"
extern int k_loader_current_disk(void);

/* Shows message n: the bitmaps are 160x12, enlarged to twice that here. */
static void show_msg(int n, u16 bg)
{
    static u32 cop[24];
    static u8 pix[40 * KMSG_H];
    const u8 *s = kmsg + n * (20 * KMSG_H / 2);
    u8 *d = pix;
    u32 *c = cop;
    int x, y, b;
    for (y = 0; y < KMSG_H / 2; y++, s += 20, d += 80)
        for (x = 0; x < 20; x++) {
            u16 w = 0;
            for (b = 0; b < 8; b++)
                if (s[x] & (1 << b)) w |= 3 << (b + b);
            ((u16 *)d)[x] = ((u16 *)d)[x + 20] = w;
        }
    *c++ = CMOVE(R_DIWSTRT, 0x2c81);
    *c++ = CMOVE(R_DIWSTOP, 0x2cc1);
    *c++ = CMOVE(R_DDFSTRT, 0x0038);
    *c++ = CMOVE(R_DDFSTOP, 0x00d0);
    *c++ = CMOVE(R_BPL1MOD, 0);
    *c++ = CMOVE(R_BPLCON1, 0);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *c++ = CMOVE(R_COLOR00, bg);
    *c++ = CMOVE(R_COLOR00 + 2, 0xeef);
    *c++ = CMOVE(R_BPL1PTH, (u32)pix >> 16);
    *c++ = CMOVE(R_BPL1PTH + 2, (u32)pix & 0xffff);
    *c++ = CWAIT(0x2c + 120, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x1200);
    *c++ = CWAIT(0x2c + 120 + KMSG_H, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *c++ = CEND;
    COP1LC = (u32)SCENE(cop);
}

/* Makes sure disk n is in a drive, asking for it if necessary.  Music
 * keeps playing. */
void k_need_disk(int n)
{
    volatile int done = 0;
    static u8 tmp[4];
    const void *prev = cur_copper;
    int shown = 0;
    if (k_loader_current_disk() == n)
        return;
    /* reading one byte from disk n makes the loader identify the disk */
    k_loader_queue(n, 1024 + 512 * 11 - 4, 2, tmp, &done);
    while (!done) {
        int w = k_loader_wanted_disk;  /* 1, 2: insert it; 3: wrong version */
        if (w && w != shown) {
            show_msg(w, w == 3 ? 0x400 : 0);
            shown = w;
        }
    }
    if (shown) {
        k_waitvbl();
        COP1LC = (u32)SCENE(prev);
    }
}

/* 512 KB chip machines mirror chip memory at 0x80000: say so instead of
 * crashing when a part first uses the upper half. */
void k_check_chip(void)
{
    volatile u32 *lo = (volatile u32 *)0x20000, *hi = (volatile u32 *)0xa0000;
    *lo = 0x12345678;
    *hi = 0x5a5aa5a5;
    if (*hi == 0x5a5aa5a5 && *lo == 0x12345678)
        return;
    show_msg(0, 0x400);
    for (;;)
        ;
}
