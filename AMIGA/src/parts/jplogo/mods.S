| void jp_lines(const struct look *k, u16 *cop, u32 row, u32 step, int n, int prev)
|   Fills in the copper list for n lines of the picture.
|   struct look { const u16 *place;  by row: its place
|                 const u16 *width;  by row: offset in widths
|                 const struct width *widths; }
|   struct width: what to add to the place, SPR0POS, SPR0CTL, SPR1POS, SPR1CTL
|   cop: the first line's instructions; row: 16.16, * 2; step: from line to
|   line; prev: where the display is after the line above.  The modulos go
|   from line to line; the last line's gets where the display is after it.
LINE = 36

	.text
	.globl	jp_lines
jp_lines:
	movem.l	d2-d7/a2-a4,-(sp)
	movem.l	40(sp),a0-a1
	movem.l	48(sp),d0-d3		| row, step, lines, place + 32
	movem.l	(a0),a0/a2-a3
	moveq	#-2,d6
	subq.w	#1,d2
1:	move.l	d0,d4
	swap	d4
	and.w	d6,d4
	move.w	0(a0,d4.w),d5
	move.w	0(a2,d4.w),d4
	lea	0(a3,d4.w),a4
	add.w	(a4)+,d5
	move.w	(a4)+,14(a1)
	move.w	(a4)+,18(a1)
	move.w	(a4)+,26(a1)
	move.w	(a4)+,30(a1)
	move.w	d5,d7
	sub.w	d3,d7
	move.w	d7,6-LINE(a1)
	move.w	d7,10-LINE(a1)
	moveq	#32,d3
	add.w	d5,d3
	add.l	d1,d0
	lea	LINE(a1),a1
	dbra	d2,1b
	move.w	d3,6-LINE(a1)
	movem.l	(sp)+,d2-d7/a2-a4
	rts
