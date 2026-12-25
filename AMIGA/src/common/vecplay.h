/* Vector animation player, see vecplay.c */
#ifndef VECPLAY_H
#define VECPLAY_H
#include "kernel.h"

struct va_anim {
    const u8 *pal, *pts, *edges, *moves;    /* streams from tools/vecanim.py */
    s16 keys;                               /* key frames */
    s16 fields;                             /* screen refreshes from one to the next */
    s16 planes, h;
};

/* copper lists and pictures (planes interleaved, 40 bytes per row): */
extern u8 *va_buf[3];
extern u32 *va_cop[3];
/* writes the colours of the next picture (16, by plane bits) into copper
 * list b */
extern void (*va_colours)(int b, const u16 *pal);

void va_init(const struct va_anim *a);
/* Prepares and draws the next picture; it shows up by itself.  Returns 0 at
 * the end of the animation. */
int va_frame(void);
/* Pictures the part draws itself, after the animation or in place of it:
 * va_next gives the field (since the start) the next one is for, at 50 per
 * second; va_picture waits for an empty buffer and returns its number, the
 * area (first word, words, first row, rows) is what will be drawn in;
 * va_ready hands it over. */
u32 va_next(void);
int va_picture(int x, int w, int y, int h);
void va_ready(void);
/* Waits until the last picture is on the screen, ends the player. */
void va_end(void);

#endif
