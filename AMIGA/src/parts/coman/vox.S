| 3DSINFLD: ray march screen columns through the wave landscape.
|
| void vox(struct view *v, struct col *c, int n)
|   draws n columns, every second one.
|   struct view { s32 xa, ya, dxa, dya; s16 x, y; const s16 *w1mid, *w2mid;
|                 const u16 *cols; }
|     xa/ya: steps in the wave tables (bytes) along the column's ray, 16.16,
|     dxa/dya: from one drawn column to the next; x/y: where the camera is;
|     w1mid..: the middle of the tables; cols: colours for height 0, 64 bytes
|     per unit of height
|   struct col { u16 *bottom, *end; s16 first; }
|     bottom: copper colour word of the lowest cell, rows go up by two
|     lines; end: the cell above the landscape as it is on the screen;
|     first: 2 * the step to start at (a little before the last first hit)

LSLOT = 176
FIRST = 8

	.text
	.globl	vox
vox:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a5
	move.l	52(sp),a0
	movem.l	20(a5),a1-a2
.Lcol:
	move.l	a0,-(sp)
	move.l	(a0),a3
	move.w	FIRST(a0),d3
	move.l	28(a5),a6
	movem.l	(a5),d4-d7
	add.l	d4,d6
	add.l	d5,d7
	movem.l	d6-d7,(a5)
	moveq	#-2,d0
	swap	d4
	swap	d5
	and.w	d0,d4
	and.w	d0,d5
	move.w	d3,d0			| the step before, + 1
	add.w	#DIST0-1,d0
	move.w	d0,d1
	muls	d4,d0
	muls	d5,d1
	add.w	16(a5),d0
	add.w	18(a5),d1
	add.w	d4,d4			| near: every second
	add.w	d5,d5
	move.w	#2*SLOPE0,d7
	lea	.Lray(pc),a4
	move.w	0(a4,d3.w),d6
	lea	.Lstart(pc),a4
	add.w	0(a4,d3.w),a4
	jmp	(a4)

	.include "coman_steps.i"

.Ldone:	| black where the landscape was before
	move.l	(sp)+,a0
	move.l	4(a0),d0
	move.l	a3,4(a0)
	moveq	#0,d1
	bra.s	2f
1:	move.w	d1,(a3)
	move.w	d1,LSLOT(a3)
	lea	-2*LSLOT(a3),a3
2:	cmp.l	d0,a3
	bhi.s	1b
	lea	2*10(a0),a0
	subq.l	#1,56(sp)
	bne	.Lcol
	movem.l	(sp)+,d2-d7/a2-a6
	rts
