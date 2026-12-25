/* Optimal voice allocation (used by tools/opt_alloc.py).
 *
 * Every tick each of the 8 voices is off, on a left or on a right Paula
 * channel (2 of each).  The cost of a choice is how much the loudness in
 * each frequency band differs from the full mix, in both ears; notes cut
 * short or started late cost extra.  The cheapest path through the whole
 * song is found by dynamic programming (nothing is decided locally).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <float.h>

#define NV 8
#define NG 6561                 /* 3^8 */
#define L(e) sqrtf(sqrtf(e))    /* energy -> loudness (exponent 0.25) */

/* E[t][v][b]: band energy; pan: energy share in the voice's own / other ear
 * off[t][v]:  cost of not playing a note that starts at t
 * cut[t][v]:  cost of silencing voice v at t in mid-note
 * late[t][v]: cost of starting voice v at t in mid-note
 * trig[t][v]: 1 = a new note starts, 2 = voice silent
 * pairs[t]: bit k = the two voices of pair k (PA, PB) can share a channel
 * out[t][v]: 0 off, 1 left, 2 right */
static const int PA[12] = {0,0,0,2,2,4, 1,1,1,3,3,5}, PB[12] = {2,4,6,4,6,6, 3,5,7,5,7,7};

/* can the voices of this choice share 2 channels per side? */
static int fits(const int *d, unsigned pm, int nl, int nr)
{
    int k, j, s = 0;
    unsigned ok = 0;
    for (k = 0; k < 12; k++)
        if (pm >> k & 1 && d[PA[k]] && d[PA[k]] == d[PB[k]]) ok |= 1u << k;
    for (s = 1; s <= 2; s++) {
        int need = (s == 1 ? nl : nr) - 2, got = 0;
        for (k = 0; k < 12; k++) if (ok >> k & 1 && d[PA[k]] == s) {
            if (!got) got = 1;
            for (j = 0; j < k; j++)
                if (ok >> j & 1 && d[PA[j]] == s && PA[j] != PA[k] && PA[j] != PB[k] && PB[j] != PA[k] && PB[j] != PB[k]) got = 2;
        }
        if (got < need) return 0;
    }
    return 1;
}

int pick_voices(int nt, int nb, const float *E, const float *miss, const float *cut, const float *late,
           const unsigned char *trig, const unsigned short *pairs, float near, float far, float cross, unsigned char *out)
{
    static int pw[NV + 1], val[NG], dig[NG][NV], nl[NG], nr[NG];
    int nval = 0, i, v, t, b;
    pw[0] = 1;
    for (v = 0; v < NV; v++) pw[v + 1] = pw[v] * 3;
    for (i = 0; i < NG; i++) {
        int l = 0, r = 0;
        for (v = 0; v < NV; v++) { dig[i][v] = i / pw[v] % 3; l += dig[i][v] == 1; r += dig[i][v] == 2; }
        if (l <= 4 && r <= 4) val[nval++] = i;
        nl[i] = l; nr[i] = r;
    }
    float *cost = malloc(NG * sizeof(float)), *nc = malloc(NG * sizeof(float));
    unsigned short *from = malloc(NG * 2), *nf = malloc(NG * 2);
    unsigned short *back = malloc((size_t)nt * NG * 2);
    float *Tl = malloc(nb * 4), *Tr = malloc(nb * 4);
    if (!back) return 1;
    for (i = 0; i < NG; i++) cost[i] = FLT_MAX / 4;
    cost[0] = 0;
    for (t = 0; t < nt; t++) {
        const float *e = E + (size_t)t * NV * nb;
        for (i = 0; i < NG; i++) from[i] = i;
        /* change the voices one after the other (the costs add up) */
        for (v = 0; v < NV; v++) {
            int s = pw[v], tr = trig[t * NV + v];
            float c = cut[t * NV + v], la = late[t * NV + v], ms = miss[t * NV + v];
            float m[3][3];
            int x, y;
            for (x = 0; x < 3; x++) for (y = 0; y < 3; y++) {
                if (tr == 2) m[x][y] = y ? 1e12f : 0;           /* silent: off */
                else if (tr == 1) m[x][y] = y ? 0 : ms;
                else m[x][y] = x == y ? 0 : !y ? c : !x ? la : c + la;
                if (y && y - 1 != (v & 1)) m[x][y] += tr ? cross : 0;
            }
            for (i = 0; i < NG; i++) {
                int d = dig[i][v], base = i - d * s;
                float best = cost[base] + m[0][d];
                int bi = base;
                float q = cost[base + s] + m[1][d];
                if (q < best) best = q, bi = base + s;
                q = cost[base + 2 * s] + m[2][d];
                if (q < best) best = q, bi = base + 2 * s;
                nc[i] = best; nf[i] = from[bi];
            }
            float *tc = cost; cost = nc; nc = tc;
            unsigned short *tf = from; from = nf; nf = tf;
        }
        for (b = 0; b < nb; b++) {
            float l = 0, r = 0;
            for (v = 0; v < NV; v++) {
                float q = e[v * nb + b];
                l += q * (v & 1 ? far : near); r += q * (v & 1 ? near : far);
            }
            Tl[b] = L(l); Tr[b] = L(r);
        }
        memcpy(back + (size_t)t * NG, from, NG * 2);
        for (i = 0; i < NG; i++) nc[i] = FLT_MAX / 4;
        for (i = 0; i < nval; i++) {
            int st = val[i], on[NV], sd[NV], n = 0, k;
            if (cost[st] > 1e11f) continue;
            if (nl[st] > 2 || nr[st] > 2) {
                if (!pairs || !pairs[t] || !fits(dig[st], pairs[t], nl[st], nr[st])) continue;
            }
            for (v = 0; v < NV; v++) if (dig[st][v]) { on[n] = v; sd[n++] = dig[st][v]; }
            float c = 0;
            for (b = 0; b < nb; b++) {
                float l = 0, r = 0;
                for (k = 0; k < n; k++) {
                    float q = e[on[k] * nb + b];
                    if (sd[k] == 1) l += q * near, r += q * far; else r += q * near, l += q * far;
                }
                c += fabsf(L(l) - Tl[b]) + fabsf(L(r) - Tr[b]);
            }
            nc[st] = cost[st] + c;
        }
        float *tc = cost; cost = nc; nc = tc;
    }
    int best = 0;
    for (i = 1; i < NG; i++) if (cost[i] < cost[best]) best = i;
    printf("  allocation cost %.1f\n", cost[best]);
    for (t = nt - 1; t >= 0; t--) {
        for (v = 0; v < NV; v++) out[t * NV + v] = dig[best][v];
        best = back[(size_t)t * NG + best];
    }
    return 0;
}
