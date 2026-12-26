/*
 * Paula register-stream replayer.
 *
 * The stream (built by tools/s3m2paula.py + tools/mkstream.py) contains one
 * record per music tick.  Ticks are driven by CIA-B timer A at the module's
 * exact tempo.  Records are read one tick ahead, which leaves the CPU a
 * tick to write the voices it adds (mixer.c); what a record means for the
 * hardware is kept in struct due until its tick comes:
 *   phase 0  the channels that get a new sample are switched off
 *   phase 1  (0.7 ms later, CIA-B timer B) periods, volumes, DMA on
 *   phase 2  (0.7 ms later) the loops
 */
#include "kernel_int.h"
#include "files.h"

struct smp {
    u32 off;
    u16 len, lb, ll;
} __attribute__((packed));

struct stream_hdr {
    u32 magic;             /* 'SRSM' */
    u16 nchunks;
    u16 maxchunk;
    u16 allmix;            /* 1: all 8 voices, most of them mixed */
    u16 unused;
    u32 chunk[1];          /* nchunks + 1 offsets, relative to header */
};

volatile s16 k_mus_order, k_mus_row, k_mus_plusflags;
volatile s32 k_mus_frame;
/* row history: the tick each of the last 128 rows started on, so a part
 * that starts late can tell how far the music is past its sync point */
static u32 abs_tick;
static struct { u8 o, r; u32 t; } rowhist[128];
static u8 rowpos;

s32 k_mus_ticks_since(int o, int r)
{
    int i, p = rowpos;
    for (i = 0; i < 128; i++) {
        p = (p - 1) & 127;
        if (rowhist[p].o == o && rowhist[p].r == r && rowhist[p].t)
            return abs_tick - rowhist[p].t;
    }
    return -1;
}
volatile u8 k_mus_volume = 64;

static volatile int playing;
static const u8 *bank_pcm;
static const u8 *mix_pcm;       /* samples the mixer reads: a fast RAM copy if there is one */

/* WHDLoad: the fast pool after the three disk images in ExpMem (see slave.S) */
#define FASTPOOL 0x58000
u8 *k_fast_pool(void)
{
    extern u8 *k_ramdisk;
    extern void *k_whd_resload;
    return k_whd_resload && k_ramdisk ? k_ramdisk + 2 * 901120 + EXTRA_SIZE : 0;
}
static const struct smp *bank_tab;
static const struct stream_hdr *stream;
static const u8 *sp;            /* read pointer into the current chunk buffer */
static int cur_chunk, cur_buf;
static volatile int need_chunk = -1;   /* chunk to decode into the other buffer */
static volatile int ready_chunk = -1;  /* chunk that is decoded in the other buffer */
static int skip;
static u32 clocks;              /* Paula clocks per tick */

static struct due {
    u8 any, off, trig;          /* channel masks */
    u8 setper, setvol;
    u8 mark, order, row, plus;
    u16 len[4], looplen[4];
    u32 lc[4], loop[4];
    u16 per[4];
    u8 vol[4];
} dues[2], *due = dues, *act;   /* due: next tick, act: this one */
static u8 dmaphase;
static u8 chvol[4];             /* as set, without the master volume */
static u16 per[4];              /* as read */
static u8 cur_master = 64;
static volatile int fade_speed, fade_acc;

static inline u8 *chunkbuf(int i) { return (u8 *)(CHUNK_BUF + i * CHUNK_SIZE); }

static void set_tempo(u16 v)
{
    clocks = ((u32)v + 1) * 5;  /* (the timer counts to 0) */
    CIAB_TALO = v & 0xff;
    CIAB_TAHI = v >> 8;
}

void k_music_init(void)
{
    playing = 0;
    CIAB_CRA = 0x00;
    CIAB_CRB = 0x00;
    CIAB_ICR = 0x7f;
    (void)CIAB_ICR;
    set_tempo(14188);
    CIAB_CRA = 0x11;                  /* continuous, force load, start */
    CIAB_ICR = 0x83;                  /* enable timer A and B interrupts */
    k_mix_init();
    INTENA = INTF_SETCLR | INTF_EXTER;
}

static void silence(void)
{
    int i;
    dmaphase = 0;
    k_mix_reset();
    DMACON = DMAF_AUD0 | DMAF_AUD1 | DMAF_AUD2 | DMAF_AUD3;
    for (i = 0; i < 4; i++) {
        AUDVOL(i) = 0;
        chvol[i] = 0;
    }
    memset(dues, 0, sizeof(dues));
}

void k_music_stop(void)
{
    playing = 0;
    silence();
}

void k_music_start(const void *bank, const void *str)
{
    const u8 *b = (const u8 *)bank;
    u16 n = *(const u16 *)b;
    u32 tab = 2 + n * 10;
    k_music_stop();
    tab = (tab + 3) & ~3u;
    bank_tab = (const struct smp *)(b + 2);
    bank_pcm = b + tab;
    mix_pcm = bank_pcm;
    stream = (const struct stream_hdr *)str;
    cur_chunk = 0;
    cur_buf = 0;
    k_unpack((const u8 *)stream + stream->chunk[0], chunkbuf(0));
    sp = chunkbuf(0);
    ready_chunk = -1;
    need_chunk = stream->nchunks > 1 ? 1 : -1;
    skip = 0;
    k_mus_order = k_mus_row = 0;
    k_mus_plusflags = 0;
    k_mus_frame = 0;
    memset(rowhist, 0, sizeof(rowhist));
    fade_speed = 0;
    k_mus_volume = 64;
    cur_master = 64;
    {
        /* all voices mixed and WHDLoad's fast memory there: the mixer
         * reads its samples (and volume table) from a fast RAM copy; on an
         * accelerator chip RAM is behind the slow 7 MHz bus */
        u8 *pool = k_fast_pool();
        k_mix_fast(0);
        if (pool && stream->allmix) {
            u32 end = 4, i;
            for (i = 0; i < n; i++) {
                u32 e = bank_tab[i].off + (u32)bank_tab[i].len * 2;
                if (e > end) end = e;
            }
            if (0x2600 + end <= FASTPOOL) {
                memcpy(pool + 0x2600, bank_pcm, end);
                mix_pcm = pool + 0x2600;
                k_mix_fast(pool);
            }
        }
    }
    playing = 1;
}

void k_music_fade(int speed) { fade_acc = 0; fade_speed = speed; }

int k_mus_playing(void) { return playing; }

/* Decodes the next chunk; called from the low priority VBL section. */
void k_music_slow(void)
{
    int c = need_chunk;
    if (c >= 0 && stream && k_music_there(stream->chunk[c + 1])) {
        k_unpack((const u8 *)stream + stream->chunk[c], chunkbuf(cur_buf ^ 1));
        ready_chunk = c;
        need_chunk = -1;
    }
    if (fade_speed && k_mus_volume) {
        fade_acc += fade_speed;
        while (fade_acc >= 16 && k_mus_volume) {
            fade_acc -= 16;
            k_mus_volume--;
        }
    }
}

static inline u16 rd16(const u8 *p) { return (p[0] << 8) | p[1]; }

static u16 mstep[8];

/* a voice of a ring */
static void ring_event(int v)
{
    u8 cf = *sp++;
    if (cf & 1) {
        const struct smp *s = &bank_tab[sp[0]];
        k_mix_trigger(v, mix_pcm + s->off, (u32)s->len * 2, (u32)s->lb * 2,
                      (u32)s->ll * 2, (u32)rd16(sp + 1) * 2);
        sp += 3;
    }
    if (cf & 2)
        k_mix_step(v, mstep[v] += (s8)*sp++);
    if (cf & 4) {
        k_mix_step(v, mstep[v] = rd16(sp));
        sp += 2;
    }
    if (cf & 8)
        k_mix_volume(v, *sp++);
    if (cf & 16)
        k_mix_stop(v);
}

static void channel_event(int ch)
{
    struct due *d = due;
    u8 cf = *sp++, bit = 1 << ch;
    if (cf & 1) {
        const struct smp *s = &bank_tab[sp[0]];
        u16 offw = rd16(sp + 1);
        const u8 *base = bank_pcm + s->off;
        sp += 3;
        if (k_ring_on(ch)) k_ring_stop(ch);
        d->lc[ch] = (u32)(base + (u32)offw * 2);
        d->len[ch] = s->len > offw ? s->len - offw : 1;
        d->loop[ch] = s->ll ? (u32)(base + (u32)s->lb * 2) : (u32)bank_pcm;   /* 4 zero bytes */
        d->looplen[ch] = s->ll ? s->ll : 1;
        d->off |= bit;
        d->trig |= bit;
    }
    if (cf & 2) {
        per[ch] += (s8)*sp++;
        d->setper |= bit;
    }
    if (cf & 4) {
        per[ch] = rd16(sp);
        sp += 2;
        d->setper |= bit;
    }
    d->per[ch] = per[ch];
    if (cf & 8) {
        d->vol[ch] = *sp++;
        d->setvol |= bit;
    }
    if (cf & 16) {
        if (k_ring_on(ch)) k_ring_stop(ch);
        d->off |= bit;
    }
    if (cf & 32) {
        k_ring_stop(ch);               /* (voices of a ring before this one) */
        d->lc[ch] = (u32)k_ring_start(ch, &d->len[ch]);
        d->loop[ch] = RING_BUF + ch * RING_SIZE;
        d->looplen[ch] = RING_SIZE / 2;
        d->off |= bit;
        d->trig |= bit;
    }
    d->any = 1;
}

/* reads the next tick into due */
static void read_tick(void)
{
    u8 f;
    int ch;
    if (skip) {
        skip--;
        return;
    }
again:
    f = *sp++;
    if (f & 0x80) {
        if (f == 0x81) {               /* end of chunk */
            if (ready_chunk != cur_chunk + 1) {
#ifdef MUSSTALL
                { extern volatile u32 k_dbg_val; k_dbg_val++; }
#endif
                sp--;                  /* next chunk not decoded yet: stall */
                return;
            }
            cur_chunk++;
            cur_buf ^= 1;
            sp = chunkbuf(cur_buf);
            ready_chunk = -1;
            if (cur_chunk + 1 < stream->nchunks)
                need_chunk = cur_chunk + 1;
            goto again;
        }
        playing = 0;                   /* end of song */
        silence();
        return;
    }
    if ((f & 0xc0) == 0x40) {
        skip = (f & 63) - 1;
        return;
    }
    if (f & 0x20) {
        /* (the timer takes it at the start of the tick it is for) */
        set_tempo(rd16(sp));
        sp += 2;
    }
    if (f & 0x18) {
        static u8 at[3];                /* order, row, plus */
        if (f & 0x10) {
            at[0] = *sp++;
            at[1] = *sp++;
            at[2] = *sp++;
        } else
            at[1]++;
        due->mark = 1;
        due->order = at[0];
        due->row = at[1];
        due->plus = at[2];
    }
    if (f & 1) {
        u8 mask = *sp++;
        for (ch = 0; ch < 4; ch++)
            if (mask & (1 << ch))
                channel_event(ch);
    }
    if (f & 2) {
        u8 mask = *sp++;
        for (ch = 0; ch < 8; ch++)
            if (mask & (1 << ch))
                ring_event(ch);
    }
}

static void timer_b(void)
{
    CIAB_TBLO = 0xf4;
    CIAB_TBHI = 0x01;
    CIAB_CRB = 0x19;                   /* one-shot, force load, start */
}

void k_music_tick(void)
{
    struct due *d;
    int ch;
    if (!playing)
        return;
    k_mus_frame++;
    abs_tick++;
    if (cur_master != k_mus_volume) {
        cur_master = k_mus_volume;
        for (ch = 0; ch < 4; ch++)
            AUDVOL(ch) = (chvol[ch] * cur_master) >> 6;
    }
    if (dmaphase) {
        /* (the last tick's phases were held up: do them now) */
        k_music_dma();
        if (dmaphase) k_music_dma();
    }
    act = d = due;
    due = d == dues ? dues + 1 : dues;
    if (d->any) {
        if (d->off) DMACON = d->off;
        dmaphase = 1;
        timer_b();
        for (ch = 0; ch < 4; ch++)
            if (d->trig & (1 << ch)) {
                AUDLC(ch) = d->lc[ch];
                AUDLEN(ch) = d->len[ch];
            }
    }
    if (d->mark) {
        k_mus_order = d->order;
        k_mus_row = d->row;
        k_mus_plusflags = d->plus;
        rowhist[rowpos].o = d->order;
        rowhist[rowpos].r = d->row;
        rowhist[rowpos].t = abs_tick;
        rowpos = (rowpos + 1) & 127;
#if defined(DEBUG_OVERLAY) && !defined(FPSSTAT) && !defined(V3PROF) && !defined(MUSSTALL)
        {
            extern volatile u32 k_dbg_val;
            k_dbg_val = ((u32)k_mus_order << 24) | ((u32)k_mus_row << 16) | ((u32)k_mus_plusflags << 8) | (k_mus_plus() & 0xff);
        }
#endif
    }
    due->any = due->off = due->trig = due->setper = due->setvol = due->mark = 0;
    read_tick();
    k_ring_tick(clocks, per);
}

void k_music_dma(void)
{
    struct due *d = act;
    int ch;
    if (dmaphase == 1) {
        for (ch = 0; ch < 4; ch++) {
            u8 bit = 1 << ch;
            if (d->setper & bit)
                AUDPER(ch) = d->per[ch];
            if (d->off & ~d->trig & bit) {
                AUDVOL(ch) = 0;
                chvol[ch] = 0;
            }
            if (d->setvol & bit) {
                chvol[ch] = d->vol[ch];
                AUDVOL(ch) = (chvol[ch] * cur_master) >> 6;
            }
        }
        if (d->trig) {
            DMACON = DMAF_SETCLR | d->trig;
            dmaphase = 2;
            timer_b();
        } else
            dmaphase = 0;
    } else if (dmaphase == 2) {
        for (ch = 0; ch < 4; ch++)
            if (d->trig & (1 << ch)) {
                AUDLC(ch) = d->loop[ch];
                AUDLEN(ch) = d->looplen[ch];
            }
        dmaphase = 0;
    }
}

/* Testing aid: runs the stream silently until the given order is reached. */
void k_music_skip_to(int order)
{
    u8 v[4], r = 0;
    int c;
    while (playing && k_mus_order < order) {
        if (need_chunk >= 0)
            k_music_slow();
        k_music_tick();
        if (dmaphase) k_music_dma();
        dmaphase = 0;
    }
    /* notes that began before stay silent; the rings go on */
    for (c = 0; c < 4; c++) {
        v[c] = chvol[c];
        if (k_ring_on(c)) r |= 1 << c;
    }
    silence();
    for (c = 0; c < 4; c++) {
        AUDPER(c) = per[c];
        AUDVOL(c) = chvol[c] = v[c];
        if (r & (1 << c)) {
            due->lc[c] = (u32)k_ring_start(c, &due->len[c]);
            due->loop[c] = RING_BUF + c * RING_SIZE;
            due->looplen[c] = RING_SIZE / 2;
            due->off |= 1 << c;
            due->trig |= 1 << c;
            due->any = 1;
        }
    }
}

/* nonzero once the music is at or past order o, row r: marker waits use
 * it so a part that comes a little late does not wait a whole cycle */
int k_mus_after(int o, int r)
{
    return k_mus_order > o || (k_mus_order == o && k_mus_row >= r);
}

int k_mus_plus(void)
{
    int row = k_mus_row, d;
    switch (k_mus_plusflags) {
    case 0:
        return -32;
    case 1:
        d = row - 64;
        return d < -32 ? -32 : d;
    case 2:
        return row < 32 ? row : -32;
    default:
        if (row > 32) {
            d = row - 64;
            return d < -32 ? -32 : d;
        }
        return row < 32 ? row : -32;
    }
}
