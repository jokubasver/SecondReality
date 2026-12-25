/* Runs the vector animation player's decoder on the PC and writes the lines
 * it would draw, for the check against the converter (tools/vacheck.py):
 *   vaplay <fields per picture> > lines.txt
 * Per picture: "p field", colours; per edge "x0 y0 x1 y1 planes". */
#include "kernel.h"
#include <stdlib.h>
static u32 k_frames;
static void *k_blit_hook, *k_vbl_hook;
static u16 COPJMP1, BLTADAT, BLTBDAT, INTENA, INTREQ;
#define INTF_SETCLR 0x8000
#define INTF_BLIT 0x40
#ifndef DMAF_BLTDONE
#define DMAF_BLTDONE 0x4000
#endif
static u16 VPOSR, VHPOSR;
enum { R_COP2LCH = 0x84, R_COPJMP2 = 0x8a };
#define CEND 0xfffffffe
#define CMOVE(r, v) ((u32)(r) << 16 | (u16)(v))
#define CWAIT(y, x) 0
static void k_set_copper(void *p) {}
static void k_set_ipl(int l) {}
static void *k_alloc(u32 n) { return calloc(1, n); }
#include "vecplay.c"
#include ANIM
#define CAT_(a, b) a##_##b
#define CAT(a, b) CAT_(a, b)

void va_points(struct va_pt *p, int n, int adv)
{
    for (; n--; p++)
        p->pos += adv * p->speed;
}

const u8 *va_moves(const u8 *s, struct va_pt *p, u16 *way, int n, const struct va_tab *t)
{
    for (; n--; p++, way++) {
        u8 c = *s++;
        p->pos = (p->pos & 0xff80ff00) | 0x00400080;
        if (!c) continue;
        if (c == 0x88) {
            *way = s[0] << 8 | s[1];
            s += 2;
        } else {
            *way += t->change[c];
        }
        p->speed = t->speed_x[*way >> 8] + t->speed_y[*way & 255];
    }
    return s;
}

u16 *va_edges(const struct va_edge *e, int n, const struct va_pt *p, u16 *l, const struct va_scr *t) { return l; }
void va_lines(const u16 *l, const u16 *e, u8 *p) {}

int main(int argc, char **argv)
{
    static const struct va_anim a = { CAT(PRE, pal), CAT(PRE, pts), CAT(PRE, edges), CAT(PRE, moves),
                                      CAT(UP, KEYS), CAT(UP, FIELDS), PLANES, 150 };
    int st = atoi(argv[1]), i;
    u32 f;
    va_init(&a);
    for (f = 0; advance(f); f += st) {
        printf("p %d %d", f, step);
        for (i = 0; i < 1 << PLANES; i++) printf(" %x", pal[i]);
        for (i = 0; i < PLANES; i++) printf(" %d %d %d %d", now[i].x, now[i].w, now[i].y, now[i].h);
        printf("\n");
        for (i = 0; i < nedge; i++) {
            u32 p = pt[edge[i].a >> 3].pos, q = pt[edge[i].b >> 3].pos;
            printf("%d %d %d %d %d\n", p >> 23, p >> 8 & 255, q >> 23, q >> 8 & 255, edge[i].planes);
        }
    }
    fprintf(stderr, "%d key frames of %d\n", key, a.keys);
    return 0;
}
