| PLZPART plasma cube: texture, polygon edges and texture spans.

	.text

| void cube_tex(u32 *dst, const s16 *wave, const u32 *shade)
|   a row of 32 texels: shade[wave[5 * i]]  (wave: byte offsets)
	.globl	cube_tex
cube_tex:
	move.l	a2,-(sp)
	movem.l	8(sp),a0-a2
	.set	i,0
	.rept	32
	move.w	10*i(a1),d0
	move.l	0(a2,d0.w),(a0)+
	.set	i,i+1
	.endr
	move.l	(sp)+,a2
	rts

| void cube_edge(s16 *end, int rows, s32 x, int u, int v, s32 dx, int du,
|                int dv, int odd)
|   writes x, u, v (words) for each row, from the bottom row up; end: after
|   the bottom row's entry; x, dx: 16.16; odd: that is an odd row (these have
|   an x half a texel less, as their texels are half of one to the right)
	.globl	cube_edge
cube_edge:
	movem.l	d2-d7/a2,-(sp)
	move.l	32(sp),a0
	move.w	38(sp),d0
	mulu	#6,d0
	move.l	a0,a1
	sub.l	d0,a1			| the top row's entry
	move.w	40(sp),d0
	move.w	42(sp),d7		| x's fraction
	move.w	46(sp),d1
	move.w	50(sp),d2
	move.w	52(sp),d3
	lea	54(sp),a2		| the step's fraction
	move.w	58(sp),d4
	move.w	62(sp),d5
	move.w	d3,d6
	sub.w	#128,d3			| from odd to even
	add.w	#128,d6			| from even to odd
	tst.w	66(sp)
	beq.s	1f
	sub.w	#128,d0
	exg	d3,d6
1:	movem.w	d0-d2,-(a0)
	cmp.l	a1,a0
	beq.s	2f
	sub.w	(a2),d7
	subx.w	d6,d0
	sub.w	d4,d1
	sub.w	d5,d2
	movem.w	d0-d2,-(a0)
	sub.w	(a2),d7
	subx.w	d3,d0
	sub.w	d4,d1
	sub.w	d5,d2
	cmp.l	a1,a0
	bne.s	1b
2:	movem.l	(sp)+,d2-d7/a2
	rts

| void cube_face(const struct face *f)
|   struct face { const s16 *l, *r; u8 *dst; const u8 *tex; const s16 *rec;
|                 s16 rows, width; }
|   l, r: x (32 per pixel, 256 per texel; from the row's first one), u (1024
|   per texel), v (256 per row) of the left and the right edge of each row;
|   dst: chunky row (40 texels, longs); tex: rows of 256 bytes; rec: 32768 /
|   width; rows: number; width: of the widest row, in texels.
|
|   On a row the texture is walked in a straight line, so the texels are
|   always as far apart, and from one row to the next this changes only a
|   little: a row is a run of  move.l offset(a0),-(a1),  and the offsets are
|   renewed when they are off by too much.  The texel in the middle of a row is
|   always the right one, so that half of this error is left at either end.
BAND = 4				| rows from check to check
BIAS = 128				| keeps the columns' part positive
TOLU = 1024				| a texel and 1.5 rows over a whole row
TOLV = 384
MAXW = 80
ROWS = 0				| on the stack
WIDTH = 2
ODU = 4					| steps in the code
ODV = 6
REC = 8
LEFT = 12
W = 14					| texels of the band's middle row
MID = 16
DU = 20					| the last steps worked out
DV = 24
CORR = 28				| u, v from a place in a texel to its middle
FRAME = 60

	.globl	cube_face
cube_face:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a0
	lea	-FRAME(sp),sp
	movem.l	(a0)+,a3-a6
	move.l	(a0)+,REC(sp)
	move.w	(a0)+,ROWS(sp)
	move.w	(a0)+,WIDTH(sp)
	move.l	#0x7fff7fff,ODU(sp)
	lea	.Lcells(pc),a2
	moveq	#40,d5
	moveq	#-4,d6

.Lband:	move.w	ROWS(sp),d7
	beq	.Ldone
	cmp.w	#BAND,d7
	bls.s	1f
	moveq	#BAND,d7
1:	sub.w	d7,ROWS(sp)
	move.w	d7,d0			| the texture's steps on the middle row
	lsr.w	#1,d0
	move.w	ROWS(sp),LEFT(sp)	| rows after it
	add.w	d0,LEFT(sp)
	add.w	d0,d0
	move.w	d0,d1
	add.w	d0,d0
	add.w	d1,d0
	lea	0(a3,d0.w),a0
	lea	0(a4,d0.w),a1
	subq.w	#1,d7
	move.l	a0,MID(sp)
	bsr	.Lsteps
	move.w	d2,W(sp)
	bsr	.Lfar
	bls	.Lrow

	| new offsets: rather for a row further down, if they do here as well
	move.w	d0,ODU(sp)
	move.w	d1,ODV(sp)
	moveq	#8,d0
	cmp.w	LEFT(sp),d0
	bls.s	1f
	move.w	LEFT(sp),d0
	beq.s	3f
1:	move.w	d0,LEFT(sp)
	move.l	MID(sp),a0
	add.w	d0,d0
	move.w	d0,d1
	add.w	d0,d0
	add.w	d1,d0
	lea	0(a0,d0.w),a0
	move.l	a0,a1
	add.l	a4,a1
	sub.l	a3,a1
	bsr	.Lsteps
	bsr	.Lfar
	bls.s	3f
	move.w	LEFT(sp),d0
	lsr.w	#1,d0
	bne.s	1b
	move.l	MID(sp),a0
	move.l	a0,a1
	add.l	a4,a1
	sub.l	a3,a1
	bsr	.Lsteps
	bra.s	4f
3:	move.l	DU(sp),d0
	move.l	DV(sp),d1
4:	move.l	d0,a0
	move.l	d1,a1
	swap	d0
	swap	d1
	move.w	d0,ODU(sp)
	move.w	d1,ODV(sp)
	move.w	WIDTH(sp),d0
	addq.w	#3,d0
	lsr.w	#2,d0
	movem.l	d5/d7,-(sp)
	move.l	a0,d4
	rol.l	#8,d4			| fraction, whole (in the lowest byte)
	move.l	a1,d5
	swap	d5
	move.l	#BIAS+2,d2		| (half a texel for rounding)
	move.w	#0x0080,d3
	moveq	#0,d7
	move.l	#0x23280000,d1		| move.l x(a0),-(a1)
	move.l	a2,a1
	subq.w	#1,d0
1:	.rept	4
	move.w	d3,d1
	move.b	d2,d1
	and.w	d6,d1
	move.l	d1,-(a1)
	add.l	d4,d2
	addx.w	d7,d2
	add.w	d5,d3
	.endr
	dbra	d0,1b
	jsr	k_flush_cache
	movem.l	(sp)+,d5/d7
	move.w	ODU(sp),d0		| 7/16, 5/16 ... -7/16 of the steps
	move.w	ODV(sp),d1
	move.w	d0,d2
	move.w	d1,d3
	asr.w	#3,d2
	asr.w	#3,d3
	swap	d2
	clr.w	d2
	ext.l	d3
	add.l	d3,d2
	move.w	d0,d4
	asr.w	#1,d0
	asr.w	#4,d4
	sub.w	d4,d0
	swap	d0
	clr.w	d0
	move.w	d1,d4
	asr.w	#1,d1
	asr.w	#4,d4
	sub.w	d4,d1
	ext.l	d1
	add.l	d1,d0
	lea	CORR(sp),a0
	.rept	8
	move.l	d0,(a0)+
	sub.l	d2,d0
	.endr

.Lrow:	| one row: texels d0 to d1 (rather one more than one too few, the
	| outlines are in other bitplanes)
	move.b	(a3),d0
	ext.w	d0
	move.b	(a4),d1
	ext.w	d1
	addq.w	#1,d1
	move.w	(a4),d4			| the middle of the row
	sub.w	(a3),d4
	asr.w	#1,d4			| (may be just below 0)
	add.w	(a3),d4
	move.l	2(a3),d2
	add.l	2(a4),d2
	lsr.l	#1,d2			| u, v there and then in the middle of
	move.w	d4,d3			| the texel that is there
	lsr.w	#3,d3
	and.w	#0x1c,d3
	add.l	CORR(sp,d3.w),d2
	asr.w	#6,d4			| (how many texels from the first?)
	and.w	d6,d4
	move.w	d0,d3
	add.w	d3,d3
	add.w	d3,d3
	sub.w	d4,d3
	move.w	d2,d4
	swap	d2
	lsr.w	#8,d2
	move.b	d2,d4
	and.w	#0x7ffc,d4
	sub.w	-2(a2,d3.w),d4
	lea	0(a6,d4.w),a0
	addq.l	#6,a3
	addq.l	#6,a4
	tst.w	d0
	bmi.s	.Lleft
.Lin:	cmp.w	d5,d1
	bgt.s	.Lright
.Lin2:	sub.w	d1,d0
	bge.s	.Lempty
	add.w	d1,d1
	add.w	d1,d1
	lea	0(a5,d1.w),a1
	lea	160(a5),a5
	add.w	d0,d0
	add.w	d0,d0
	jmp	0(a2,d0.w)
.Lempty:
	lea	160(a5),a5
	bra	.Lnext
.Lright:
	move.w	d5,d1
	bra.s	.Lin2
.Lleft:	move.w	d0,d2			| starts left of the screen
	add.w	d2,d2
	add.w	d2,d2
	move.w	-2(a2,d2.w),d2
	sub.w	#BIAS,d2
	add.w	d2,a0
	moveq	#0,d0
	bra.s	.Lin
	.rept	MAXW
	.word	0x2328,0		| move.l x(a0),-(a1)
	.endr
.Lcells:
.Lnext:	dbra	d7,.Lrow
	bra	.Lband
.Ldone:	lea	FRAME(sp),sp
	movem.l	(sp)+,d2-d7/a2-a6
	rts

	| the steps of u and v per cell between the edges' entries a0 and a1:
	| DU, DV (8.8 in the upper word), cells: d2
.Lsteps:
	move.w	(a1),d2
	sub.w	(a0),d2
	add.w	#128,d2
	lsr.w	#8,d2
	bne.s	1f
	moveq	#1,d2
1:	add.w	d2,d2
	move.w	2(a1),d0
	sub.w	2(a0),d0
	move.w	4(a1),d1
	sub.w	4(a0),d1
	move.l	4+REC(sp),a0
	muls	0(a0,d2.w),d0
	add.l	d0,d0
	muls	0(a0,d2.w),d1
	add.l	d1,d1
	move.l	d0,4+DU(sp)
	move.l	d1,4+DV(sp)
	lsr.w	#1,d2
	rts

	| are they too far from the ones in the code (see
	| TOLU, TOLV)?  "higher": yes; d0, d1 = DU, DV (8.8)
.Lfar:	move.w	4+DU(sp),d0
	sub.w	4+ODU(sp),d0
	bpl.s	1f
	neg.w	d0
1:	mulu	4+W(sp),d0
	cmp.l	#TOLU,d0
	bhi.s	3f
	move.w	4+DV(sp),d0
	sub.w	4+ODV(sp),d0
	bpl.s	2f
	neg.w	d0
2:	mulu	4+W(sp),d0
	cmp.l	#TOLV,d0
3:	movem.w	4+DU(sp),d0		| (does not touch the flags)
	movem.w	4+DV(sp),d1
	rts

| void cube_seam(u8 *to, int rows, u32 x, s32 dx, int odd, const u32 *masks)
|   Where two faces meet: takes the pixels of masks[x & 7] from the texel to
|   the left (masks of pixels up to x: to is one texel on) or to the right
|   of the one with x.  x, dx: 16.16, per row; odd: the first row is one of
|   those half a texel to the right.
	.globl	cube_seam
cube_seam:
	movem.l	d2-d7/a2-a3,-(sp)
	movem.l	36(sp),a0/a1
	movem.l	44(sp),d2-d4/a2
	move.w	a1,d7
	subq.w	#1,d7
	moveq	#-4,d5			| the neighbour: -4, or 4 for the others
	tst.l	(a2)			| (these have the leftmost pixel)
	bmi.s	1f
	moveq	#4,d5
1:	lsl.w	#2,d4			| 4 pixels less in odd rows
	moveq	#-1,d6
	tst.w	d5
	bmi.s	2f
	moveq	#0,d6
2:	move.w	d6,a3			| 1 less with the left one (see to)
3:	move.l	d2,d0
	swap	d0
	sub.w	d4,d0
	eor.w	#4,d4
	add.l	d3,d2
	moveq	#7,d1
	and.w	d0,d1
	asr.w	#3,d0
	add.w	a3,d0
	cmp.w	#39,d0
	bcc.s	4f
	add.w	d1,d1
	add.w	d1,d1
	move.l	0(a2,d1.w),d1
	add.w	d0,d0
	add.w	d0,d0
	lea	0(a0,d0.w),a1
	move.l	(a1),d0
	move.l	0(a1,d5.w),d6
	eor.l	d0,d6
	and.l	d1,d6
	eor.l	d6,d0
	move.l	d0,(a1)
4:	lea	160(a0),a0
	dbra	d7,3b
	movem.l	(sp)+,d2-d7/a2-a3
	rts
