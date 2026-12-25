/* Runs the vector animation player's decoder on the PC and writes the lines
 * it would draw, for the check against the converter (tools/vacheck.py):
 *   gcc -w -DANIM='"u2e_anim.h"' -DPRE=u2e -DUP=U2E -Itools/host -Isrc/common -Ibuild/gen ...
 *   vaplay <fields per picture> > lines.txt
 * Per picture: "p field", colours; per edge "x0 y0 x1 y1 planes". */
#include "kernel.h"
#include <stdlib.h>
static u32 k_frames;
static void *k_blit_hook, *k_vbl_hook;
static u16 COPJMP1, BLTADAT, BLTBDAT, INTENA, INTREQ;
#define INTF_SETCLR 0x8000
#define INTF_BLIT 0x40
static void k_set_copper(void *p) {}
static void k_set_ipl(int l) {}
#include "vecplay.c"
#include ANIM
#define CAT_(a, b) a##_##b
#define CAT(a, b) CAT_(a, b)

void va_points(struct va_pt *p, struct va_scr *s, int n, int adv, const u16 *r)
{
    for (; n--; p++, s++) {
        p->x += adv * p->dx;
        p->y += adv * p->dy;
        s->x = (s16)(p->x + 32) >> 6;
        s->y = (s16)(p->y + 32) >> 6;
    }
}

u16 *va_edges(const struct va_edge *e, int n, const struct va_scr *s, u16 *l) { return l; }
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
            struct va_scr *p = &scr[edge[i].a >> 3], *q = &scr[edge[i].b >> 3];
            printf("%d %d %d %d %d\n", p->x, p->y, q->x, q->y, edge[i].planes);
        }
    }
    fprintf(stderr, "%d key frames of %d\n", key, a.keys);
    return 0;
}
