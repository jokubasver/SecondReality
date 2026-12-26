/* Runs the music player and mixer of the kernel (the real code, for
 * qemu-m68k) with a model of Paula, and writes what every channel plays:
 * per tick and channel u16 period, u8 volume, u8 on, u16 n, n samples.
 * See README; tools/host/muscheck.py compares it with ringmix.py.
 *
 *   musplay bank.smp stream.str out.bin [1 = mix at the end of the tick]
 *           [bank.trim: destroy the parts of the bank the kernel frees] */
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <sys/mman.h>
#include "../../src/kernel/music.c"

void k_set_ipl(int level) { (void)level; }
extern unsigned int unlz_asm(const void *, void *);
unsigned int k_unpack(const void *p, void *d) { return unlz_asm(p, d); }
u8 *k_ramdisk;
void *k_whd_resload;
int k_music_there(u32 upto) { (void)upto; return 1; }

static struct { int on; u32 p, left; u32 lc, len; u32 rem; u16 per; u8 vol; } pa[4];

static void *load(const char *n)
{
    FILE *f = fopen(n, "rb");
    long l;
    void *p;
    if (!f) { perror(n); exit(1); }
    fseek(f, 0, SEEK_END); l = ftell(f); rewind(f);
    p = memalign(16, l + 16);
    if (fread(p, 1, l, f) != l) exit(1);
    fclose(f);
    return p;
}

static void map(u32 a, u32 n)
{
    if (mmap((void *)a, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) { perror("mmap"); exit(1); }
}

int main(int argc, char **argv)
{
    FILE *o = fopen(argv[3], "wb");
    int late = argc > 4, c, t;
    void *bank = load(argv[1]), *str = load(argv[2]);
    int order = 999, bytes = 0;
    FILE *trim = argc > 5 ? fopen(argv[5], "r") : NULL;
    if (trim && fscanf(trim, "%d %d", &order, &bytes) != 2) order = 999;
    map(0xdff000, 0x1000); map(0xbfd000, 0x2000); map(0x10000, 0x8000);
    k_music_init();
    k_music_start(bank, str);
    for (t = 0; playing; t++) {
        u32 len = clocks;
        if (need_chunk >= 0) k_music_slow();
        k_music_tick();
        if (!playing) break;
        while (k_mus_order >= order) {
            memset((u8 *)bank + bytes, 0x55, malloc_usable_size(bank) - bytes);
            if (fscanf(trim, "%d %d", &order, &bytes) != 2) order = 999;
        }
        /* phases 1 and 2 as Paula sees them */
        for (c = 0; c < 4; c++) {
            u8 bit = 1 << c;
            if (dmaphase && act->off & bit) pa[c].on = 0;
            if (dmaphase && act->setper & bit) pa[c].per = act->per[c];
            if (dmaphase && act->trig & bit) {
                pa[c].on = 1; pa[c].p = act->lc[c]; pa[c].left = act->len[c] * 2; pa[c].rem = 0;
                pa[c].lc = act->loop[c]; pa[c].len = act->looplen[c];
            }
        }
        while (dmaphase) k_music_dma();
        if (!late) k_mix_run();
        if (t == 0) {                   /* nothing is due in the first tick */
            if (late) k_mix_run();
            continue;
        }
        for (c = 0; c < 4; c++) {
            static u8 buf[8192];
            u32 n = 0, x = pa[c].rem + len;
            if (pa[c].on)
                for (; x >= pa[c].per; x -= pa[c].per) {
                    buf[n++] = *(u8 *)pa[c].p++;
                    if (!--pa[c].left) { pa[c].p = pa[c].lc; pa[c].left = pa[c].len * 2; }
                }
            pa[c].rem = x;
            { u16 h[3]; h[0] = pa[c].per; h[1] = chvol[c] << 8 | pa[c].on; h[2] = n; fwrite(h, 2, 3, o); }
            fwrite(buf, 1, n, o);
        }
        if (late) k_mix_run();
    }
    fclose(o);
    printf("%d ticks\n", t);
    return 0;
}
