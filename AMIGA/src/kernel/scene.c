/*
 * For test versions (SCENES=1 python3 build.py --release): a line above the
 * picture with the number and name of the part and the time since the start.
 *
 * The copper shows it before it goes on to the part's own list.  Two lists
 * in turn, so that a new list of the part takes over at the same moment as
 * without this.
 */
#include "kernel_int.h"
#ifdef SCENES
#include "files.h"

#define TOP 0x24                        /* its lines on the screen: just above line 0x2c, */
#define ROWS 7                          /* where the first part starts to draw */

static const u8 font[38][7] = {         /* 0-9 : . A-Z */
    { 0x38, 0x44, 0x4c, 0x54, 0x64, 0x44, 0x38 },   /* 0 */
    { 0x10, 0x30, 0x10, 0x10, 0x10, 0x10, 0x38 },   /* 1 */
    { 0x38, 0x44, 0x04, 0x18, 0x20, 0x40, 0x7c },   /* 2 */
    { 0x78, 0x04, 0x04, 0x38, 0x04, 0x04, 0x78 },   /* 3 */
    { 0x08, 0x18, 0x28, 0x48, 0x7c, 0x08, 0x08 },   /* 4 */
    { 0x7c, 0x40, 0x78, 0x04, 0x04, 0x44, 0x38 },   /* 5 */
    { 0x18, 0x20, 0x40, 0x78, 0x44, 0x44, 0x38 },   /* 6 */
    { 0x7c, 0x04, 0x08, 0x10, 0x20, 0x20, 0x20 },   /* 7 */
    { 0x38, 0x44, 0x44, 0x38, 0x44, 0x44, 0x38 },   /* 8 */
    { 0x38, 0x44, 0x44, 0x3c, 0x04, 0x08, 0x30 },   /* 9 */
    { 0x00, 0x30, 0x30, 0x00, 0x30, 0x30, 0x00 },   /* : */
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x30 },   /* . */
    { 0x38, 0x44, 0x44, 0x7c, 0x44, 0x44, 0x44 },   /* A */
    { 0x78, 0x44, 0x44, 0x78, 0x44, 0x44, 0x78 },   /* B */
    { 0x38, 0x44, 0x40, 0x40, 0x40, 0x44, 0x38 },   /* C */
    { 0x78, 0x44, 0x44, 0x44, 0x44, 0x44, 0x78 },   /* D */
    { 0x7c, 0x40, 0x40, 0x78, 0x40, 0x40, 0x7c },   /* E */
    { 0x7c, 0x40, 0x40, 0x78, 0x40, 0x40, 0x40 },   /* F */
    { 0x38, 0x44, 0x40, 0x5c, 0x44, 0x44, 0x38 },   /* G */
    { 0x44, 0x44, 0x44, 0x7c, 0x44, 0x44, 0x44 },   /* H */
    { 0x38, 0x10, 0x10, 0x10, 0x10, 0x10, 0x38 },   /* I */
    { 0x1c, 0x08, 0x08, 0x08, 0x08, 0x48, 0x30 },   /* J */
    { 0x44, 0x48, 0x50, 0x60, 0x50, 0x48, 0x44 },   /* K */
    { 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x7c },   /* L */
    { 0x44, 0x6c, 0x54, 0x54, 0x44, 0x44, 0x44 },   /* M */
    { 0x44, 0x64, 0x54, 0x4c, 0x44, 0x44, 0x44 },   /* N */
    { 0x38, 0x44, 0x44, 0x44, 0x44, 0x44, 0x38 },   /* O */
    { 0x78, 0x44, 0x44, 0x78, 0x40, 0x40, 0x40 },   /* P */
    { 0x38, 0x44, 0x44, 0x44, 0x54, 0x48, 0x34 },   /* Q */
    { 0x78, 0x44, 0x44, 0x78, 0x50, 0x48, 0x44 },   /* R */
    { 0x3c, 0x40, 0x40, 0x38, 0x04, 0x04, 0x78 },   /* S */
    { 0x7c, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10 },   /* T */
    { 0x44, 0x44, 0x44, 0x44, 0x44, 0x44, 0x38 },   /* U */
    { 0x44, 0x44, 0x44, 0x44, 0x44, 0x28, 0x10 },   /* V */
    { 0x44, 0x44, 0x44, 0x54, 0x54, 0x6c, 0x44 },   /* W */
    { 0x44, 0x44, 0x28, 0x10, 0x28, 0x44, 0x44 },   /* X */
    { 0x44, 0x44, 0x28, 0x10, 0x10, 0x10, 0x10 },   /* Y */
    { 0x7c, 0x04, 0x08, 0x10, 0x20, 0x40, 0x7c },   /* Z */
};

static const struct { u8 id; char name[9]; } names[] = {
    { F_PART_ALKU, "ALKU" }, { F_PART_U2A, "U2A" }, { F_PART_PAM, "PAM" }, { F_PART_BEGLOGO, "BEGLOGO" },
    { F_PART_GLENZ, "GLENZ" }, { F_PART_TUNNELI, "TUNNELI" }, { F_PART_TECHNO, "TECHNO" },
    { F_PART_PANIC, "PANIC" }, { F_PART_MNTSCRL, "MNTSCRL" }, { F_PART_LENS, "LENS" }, { F_PART_PLZ, "PLZ" },
    { F_PART_DOTS, "DOTS" }, { F_PART_WATER, "WATER" }, { F_PART_COMAN, "COMAN" }, { F_PART_JPLOGO, "JPLOGO" },
    { F_PART_U2E, "U2E" }, { F_PART_ENDLOGO, "ENDLOGO" }, { F_PART_CRED, "CRED" }, { F_PART_ENDSCRL, "ENDSCRL" },
};

static u8 line[40 * ROWS] __attribute__((aligned(4)));
static u32 list[2][20];
static int cur;
static u32 next;                        /* k_frames at the next tenth */
static u8 clock[4];                     /* minutes, tens, seconds, tenths */

static void put(int x, int c)
{
    const u8 *g = 0;
    int y;
    if (c >= '0' && c <= ':') g = font[c - '0'];
    else if (c == '.') g = font[11];
    else if (c >= 'A' && c <= 'Z') g = font[12 + c - 'A'];
    for (y = 0; y < 7; y++)
        line[y * 40 + x] = g ? g[y] : 0;
}

/* for a part that sets its colours in the interrupt and not in its list */
static u16 *color1[2], part_color1;

void k_scene_color1(u16 c)
{
    int i;
    part_color1 = c;
    for (i = 0; i < 2; i++)
        if (color1[i]) *color1[i] = c;
}

/* the copper list for a list of the part */
const void *k_scene_list(const void *part)
{
    u32 *c = list[cur ^= 1], *first = c;
    *c++ = CMOVE(R_COP2LCH, (u32)part >> 16);
    *c++ = CMOVE(R_COP2LCH + 2, (u32)part & 0xffff);
    *c++ = CMOVE(R_DIWSTRT, TOP << 8 | 0x81);
    /* The window has to close before the part's list sets its pointers, and
     * the usual DIWSTOP can not end it above line 0x80: DIWHIGH can (every
     * Agnus for 1 MB has it, and writing DIWSTRT ends its effect). */
    *c++ = CMOVE(R_DIWSTOP, (TOP + ROWS) << 8 | 0xc1);
    *c++ = CMOVE(0x1e4, 0x2000);
    *c++ = CMOVE(R_DDFSTRT, 0x0038);
    *c++ = CMOVE(R_DDFSTOP, 0x00d0);
    *c++ = CMOVE(R_BPLCON1, 0);
    *c++ = CMOVE(R_BPL1MOD, 0);
    *c++ = CWAIT(TOP - 2, 0x07);            /* (later than an interrupt sets these: ALKU) */
    *c++ = CMOVE(R_BPL1PTH, (u32)line >> 16);
    *c++ = CMOVE(R_BPL1PTH + 2, (u32)line & 0xffff);
    *c++ = CMOVE(R_COLOR00 + 2, 0xff0);
    *c++ = CMOVE(R_BPLCON0, 0x1200);
    *c++ = CWAIT(TOP + ROWS, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    color1[cur] = (u16 *)c + 1;
    *c++ = CMOVE(R_COLOR00 + 2, part_color1);
    *c++ = CMOVE(R_COPJMP2, 0);
    *c++ = CEND;
    return first;
}

/* a part starts */
void k_scene_start(int id)
{
    static int n;
    const char *s;
    int i, x;
    n++;
    put(1, '0' + n / 10);
    put(2, '0' + n % 10);
    for (i = 0; i < (int)(sizeof names / sizeof *names); i++)
        if (names[i].id == id)
            for (s = names[i].name, x = 4; x < 13; x++)
                put(x, *s ? *s++ : ' ');
}

/* every vertical blank */
void k_scene_time(void)
{
    static const u8 most[4] = { 10, 6, 10, 10 }, at[4] = { 14, 16, 17, 19 };
    int i;
    if (k_frames < next) return;
    next += 5;
    put(15, ':');
    put(18, '.');
    for (i = 3; i >= 0; i--) {
        if (++clock[i] < most[i]) {
            put(at[i], '0' + clock[i]);
            break;
        }
        clock[i] = 0;
        put(at[i], '0');
    }
}
#endif
