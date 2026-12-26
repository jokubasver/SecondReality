/*
 * Bit patterns for the colour tracks of a vector animation (vecanim.py).
 *
 * A track is one colour register for as long as the same polygons use it.
 * Which number it gets decides what the blitter has to do: an edge is drawn
 * in every plane in which the numbers on its two sides differ, and a plane is
 * filled and cleared in the box around everything that has a dot in it.
 * Simulated annealing over all tracks.
 *
 * in:  tracks, planes, pictures, every; per track: first, last picture;
 *      per every-th picture: boxes n, n * { track, x0, x1 (words), y0, y1 },
 *      pairs n, n * { track, track, cost per plane }  (track -1 = black)
 * out: a number per track
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

struct box { int t, x0, x1, y0, y1; };
struct pair { int a, b, w; };
static int nt, planes, np, every;
static int *from, *to, *code;
static struct box **box; static int *nbox;
static struct pair **pr; static int *npr;
static unsigned rs = 12345;
static unsigned rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static int get(void) { int v; if (scanf("%d", &v) != 1) exit(1); return v; }

static double picture(int k)
{
    double c = 0;
    int p, i;
    for (p = 0; p < planes; p++) {
        int x0 = 99, x1 = -1, y0 = 999, y1 = 0;
        for (i = 0; i < nbox[k]; i++) {
            struct box *b = &box[k][i];
            if (!(code[b->t] >> p & 1)) continue;
            if (b->x0 < x0) x0 = b->x0;
            if (b->x1 > x1) x1 = b->x1;
            if (b->y0 < y0) y0 = b->y0;
            if (b->y1 > y1) y1 = b->y1;
        }
        if (x1 >= x0) c += 5 * (x1 - x0 + 1) * (y1 - y0);
    }
    for (i = 0; i < npr[k]; i++) {
        struct pair *q = &pr[k][i];
        int a = q->a < 0 ? 0 : code[q->a], b = q->b < 0 ? 0 : code[q->b];
        c += q->w * __builtin_popcount(a ^ b);
    }
    return c;
}

int main(int argc, char **argv)
{
    int i, j, k, n, it, rounds = argc > 1 ? atoi(argv[1]) : 400000;
    double *cur, *was, T, total = 0;
    int *best; double bestc;
    nt = get(); planes = get(); np = get(); every = get(); n = 1 << planes;
    from = calloc(nt, 4); to = calloc(nt, 4); code = calloc(nt, 4); best = calloc(nt, 4);
    for (i = 0; i < nt; i++) { from[i] = get(); to[i] = get(); }
    box = calloc(np, sizeof(*box)); nbox = calloc(np, 4);
    pr = calloc(np, sizeof(*pr)); npr = calloc(np, 4);
    for (k = 0; k < np; k++) {
        nbox[k] = get(); box[k] = calloc(nbox[k] + 1, sizeof(struct box));
        for (i = 0; i < nbox[k]; i++) { struct box *b = &box[k][i]; b->t = get(); b->x0 = get(); b->x1 = get(); b->y0 = get(); b->y1 = get(); }
        npr[k] = get(); pr[k] = calloc(npr[k] + 1, sizeof(struct pair));
        for (i = 0; i < npr[k]; i++) { struct pair *q = &pr[k][i]; q->a = get(); q->b = get(); q->w = get(); }
    }
    /* a first valid assignment (tracks come sorted by their first picture) */
    for (i = 0; i < nt; i++) {
        char used[64] = { 1 };
        for (j = 0; j < i; j++) if (to[j] >= from[i]) used[code[j]] = 1;
        for (j = 1; j < n && used[j]; j++) ;
        if (j == n) { fprintf(stderr, "too many tracks at %d\n", from[i]); return 1; }
        code[i] = j;
    }
    cur = calloc(np, sizeof(double)); was = calloc(np, sizeof(double));
    for (k = 0; k < np; k++) total += cur[k] = picture(k);
    fprintf(stderr, "codes: %.0f", total / np);
    bestc = total; memcpy(best, code, nt * 4);
    T = total / np * 3;
    for (it = 0; it < rounds; it++) {
        int a = rnd() % nt, c = 1 + rnd() % (n - 1), old = code[a], ch[64], nc = 0, lo = from[a], hi = to[a];
        double d = 0;
        T *= exp(log(0.0003) / rounds);
        if (c == old) continue;
        /* whoever has this number in the meantime takes the old one, if he can */
        for (j = 0; j < nt; j++)
            if (j != a && code[j] == c && from[j] <= to[a] && to[j] >= from[a]) {
                if (nc == 60) break;
                ch[nc++] = j;
                if (from[j] < lo) lo = from[j];
                if (to[j] > hi) hi = to[j];
            }
        if (nc == 60) continue;
        for (j = 0; j < nt && nc; j++) {
            if (j == a || code[j] != old) continue;
            for (i = 0; i < nc; i++) if (from[j] <= to[ch[i]] && to[j] >= from[ch[i]]) break;
            if (i < nc) break;
        }
        if (nc && j < nt) continue;
        code[a] = c;
        for (i = 0; i < nc; i++) code[ch[i]] = old;
        lo = (lo + every - 1) / every;
        hi /= every;
        for (k = lo; k <= hi; k++) { was[k] = cur[k]; cur[k] = picture(k); d += cur[k] - was[k]; }
        if (d <= 0 || (rnd() & 0xffffff) / 16777216.0 < exp(-d / T)) {
            total += d;
            if (total < bestc - 1) { bestc = total; memcpy(best, code, nt * 4); }
        } else {
            code[a] = old;
            for (i = 0; i < nc; i++) code[ch[i]] = c;
            for (k = lo; k <= hi; k++) cur[k] = was[k];
        }
    }
    fprintf(stderr, " -> %.0f\n", bestc / np);
    for (i = 0; i < nt; i++) printf("%d\n", best[i]);
    return 0;
}
