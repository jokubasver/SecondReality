/* The vector animation player's decoder (vecasm.S) by itself, for qemu-m68k:
 * writes the points and edges of every picture, see tools/vacheck.py. */
#include <stdio.h>
#include <string.h>
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
typedef short s16; typedef int s32;
#include ANIM
struct va_pt { s16 x, y; s32 way; };
struct va_edge { s16 a, b, planes; };
struct va_dec { const u16 *bits; u32 buf; s16 left, npt; struct va_edge *end; const u16 *tab; struct va_pt *pt; s16 *open; };
void va_decode(struct va_dec *d);
#define CAT_(a, b) a##_##b
#define CAT(a, b) CAT_(a, b)
static struct va_pt pt[512];
static s16 open_[2048];
static struct va_edge edge[512];

int main(void)
{
    static struct va_dec d;
    struct va_edge *e;
    int k;
    d.bits = CAT(TAG, bits) + 2;
    d.buf = *(const u32 *)CAT(TAG, bits);
    d.left = 16;
    d.end = edge;
    d.tab = CAT(TAG, tab);
    d.pt = pt;
    d.open = open_;
    for (k = 0; k < KEYS; k++) {
        va_decode(&d);
        printf("p %d", d.npt);
        for (e = edge; e < d.end; e++)
            printf(" %d,%d,%d,%d,%d", pt[e->a >> 3].x, pt[e->a >> 3].y, pt[e->b >> 3].x, pt[e->b >> 3].y, e->planes);
        printf("\n");
    }
    return 0;
}
