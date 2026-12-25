/* Writes the polygons of a VISU scene, in drawing order, for the vector
 * animation converter (tools/vecanim.py):
 *   vadump <first> <step num> <step den> <count> > polys.bin
 * Output frame i shows animation time first + i * num / den; between two
 * animation frames the matrices are interpolated.
 * Output (s16, little endian): per frame -1, animation frame, then per
 * polygon n, colour (index into the original 256 colours), object, then n
 * times x, y, a, b: vertex a of the object (b = -1), or a point between its
 * vertices a and b (cut off by the near plane); ends with -2. */
#include "kernel.h"
#include <stdlib.h>
static const u16 *cur;
static int v3_hook_inst;
#define V3_HOOK_POLY(pd) (cur = (pd))
#include "visu3d.c"
#ifdef SCENE_U2A
#include "u2a_scene.h"
#define SC(x) u2a_##x
#define SD(x) U2A_##x
#else
#include "u2e_scene.h"
#define SC(x) u2e_##x
#define SD(x) U2E_##x
#endif

static void put(int v) { s16 s = v; fwrite(&s, 2, 1, stdout); }
void host_fill(int n, const s16 *pt, int color);

int main(int argc, char **argv)
{
    static struct v3scene sc, prev, now;
    static u8 id[256], pl[5][6000], scratch[6080], scratch2[6080];
    struct v3screen scr;
    int first = atoi(argv[1]), num = atoi(argv[2]), den = atoi(argv[3]), cnt = atoi(argv[4]), i, a, b;
    for (i = 0; i < 256; i++) id[i] = i;
    sc.objs = SC(objs); sc.inst = SC(inst); sc.conum = SD(CONUM); sc.streams = SC(streams);
    sc.nstreams = SD(NSTREAMS); sc.kind = SD(KIND); sc.colmap = id;
#ifndef SCENE_U2A
    sc.iflags = SC(iflags);
#endif
    v3_init(&sc);
    v3_step(&sc);
    prev = sc;
    v3_step(&sc);                       /* prev = frame n, sc = frame n + 1 */
    scr.scratch = scratch; scr.scratch2 = scratch2; scr.h = 150; scr.addx = 159; scr.addy = 74;
    scr.clipy0 = 0; scr.clipy1 = 150;
    for (i = 0; i < 5; i++) scr.planes[i] = pl[i];
    for (i = 0; i < cnt; i++) {
        long t = (long)i * num;         /* in 1/den animation frames */
        int f = first + t / den, r = t % den, jump = 0;
        while (prev.frame < 1 + f && !sc.wrapped) { prev = sc; v3_step(&sc); }
        if (sc.wrapped) break;
        now = prev;
        for (a = 0; a < 9; a++) if (labs((long)sc.r0[0][a] - prev.r0[0][a]) > 3000) jump = 1;
        for (a = 0; a < V3_MAXINST; a++) {
            int j = jump || sc.on[a] != prev.on[a];
            for (b = 0; b < 9; b++) if (labs((long)sc.r0[a][b] - prev.r0[a][b]) > 6000) j = 1;
            if (r && !j)
                for (b = 0; b < 12; b++)
                    now.r0[a][b] = prev.r0[a][b] + (long long)(sc.r0[a][b] - prev.r0[a][b]) * r / den;
        }
        if (r && !jump) now.fov = prev.fov + (sc.fov - prev.fov) * r / den;
        put(-1);
        put(f);
        v3_draw(&now, &scr);
    }
    put(-2);
    fprintf(stderr, "%d frames, %d animation frames\n", i, prev.frame);
    return 0;
}

void host_fill(int n, const s16 *pt, int color)
{
    int i, k = 0, sides = cur[0] & 255, id[64][2];
    for (i = 0; i < sides; i++) {       /* as draw_poly clips it */
        int a = cur[3 + i], b = cur[3 + (i + 1) % sides];
        int ina = vo[a].z >= ZMIN, inb = vo[b].z >= ZMIN;
        if (ina) { id[k][0] = a; id[k++][1] = -1; }
        if (ina != inb) { id[k][0] = a < b ? a : b; id[k++][1] = a < b ? b : a; }
    }
    if (k != n) { fprintf(stderr, "%d points, %d expected\n", n, k); exit(1); }
    put(n);
    put(color);
    put(v3_hook_inst);
    for (i = 0; i < n; i++) { put(pt[i * 2]); put(pt[i * 2 + 1]); put(id[i][0]); put(id[i][1]); }
}
