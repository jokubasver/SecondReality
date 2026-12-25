| PLZPART plasma cube: polygon edges, texture spans and the 5 plane C2P.

	.text

| void cube_edge(s32 *end, int rows, s32 x, s32 u, s32 v, s32 dx, s32 du, s32 dv)
|   writes x, u, v for each row, from the bottom row up; end: after the
|   bottom row's entry
	.globl	cube_edge
cube_edge:
	movem.l	d2-d6,-(sp)
	move.l	24(sp),a0
	move.l	28(sp),d6
	movem.l	32(sp),d0-d5
	subq.w	#1,d6
1:	movem.l	d0-d2,-(a0)
	sub.l	d3,d0
	sub.l	d4,d1
	sub.l	d5,d2
	dbra	d6,1b
	movem.l	(sp)+,d2-d6
	rts

| void cube_rows(const s32 *l, const s32 *r, u8 *dst, const u8 *tex,
|                const u8 *sh, const s16 *rec, int rows, int odd)
|   l, r: x (16.16), u, v (8.24) of the left and right edge of each row;
|   dst: chunky row (80 bytes per row); sh: wave offset of texture row v at
|   v * 256; rec: 32768 / width; odd: the first row is an odd one (shifted
|   by half a cell, texture rows 64 on).
|   In a span: d2 = u (fraction in the high word, integer in the low byte),
|   d3 = v (8.8), d4, d5 = their steps.
CELLB = 22
	.globl	cube_rows
cube_rows:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a3
	move.l	52(sp),a4
	move.l	56(sp),a5
	move.l	60(sp),a0
	move.l	64(sp),a2
	move.l	68(sp),a6
	move.l	#158,d6
	tst.l	76(sp)
	beq.s	.Lrow
	move.l	#0x400000a0,d6
.Lrow:	move.w	(a3),d0
	move.w	(a4),d1
	sub.w	d6,d0
	sub.w	d6,d1
	asr.w	#2,d0			| first cell
	asr.w	#2,d1
	sub.w	d0,d1			| width
	ble	.Lnext
	move.w	4(a4),d4
	move.w	8(a4),d5
	move.l	4(a3),d2
	sub.w	4(a3),d4
	move.w	8(a3),d3
	sub.w	d3,d5
	cmp.w	#256,d1
	bhs	.Lwide
	move.w	d1,d7
	add.w	d7,d7
	move.w	0(a6,d7.w),d7
	muls	d7,d4
	add.l	d4,d4			| du 8.24
	muls	d7,d5
	add.l	d5,d5
	swap	d5			| dv 8.8
.Lgo:	swap	d6
	add.w	d6,d3
	swap	d6
	tst.w	d0
	bpl.s	1f
	| clip at the left
	neg.w	d0
	cmp.w	d0,d1
	ble	.Lnext
	sub.w	d0,d1
	move.l	d4,d7
	swap	d7
	muls	d0,d7
	swap	d7
	clr.w	d7
	add.l	d7,d2
	muls	d5,d0
	add.w	d0,d3
	moveq	#0,d0
1:	moveq	#80,d7
	sub.w	d0,d7
	ble	.Lnext
	cmp.w	d1,d7
	bge.s	2f
	move.w	d7,d1
2:	lea	0(a5,d0.w),a1
	rol.l	#8,d2
	rol.l	#8,d4
	moveq	#0,d7
	move.w	d1,d0			| skip (80 - n) cells of code
	lsl.w	#2,d1
	add.w	d0,d1
	add.w	d1,d1
	add.w	d0,d1
	add.w	d1,d1
	neg.w	d1
	add.w	#80*CELLB,d1
	jmp	.Lcells(pc,d1.w)
.Lcells:
	.rept	80
	move.w	d3,d1
	move.b	d2,d1
	move.w	d1,d0
	clr.b	d0
	add.w	0(a2,d0.w),d1
	move.b	0(a0,d1.w),(a1)+
	add.l	d4,d2
	addx.w	d7,d2
	add.w	d5,d3
	.endr
.Lnext:	lea	12(a3),a3
	lea	12(a4),a4
	lea	80(a5),a5
	eor.l	#0x4000003e,d6
	subq.w	#1,74(sp)
	bne	.Lrow
	movem.l	(sp)+,d2-d7/a2-a6
	rts
.Lwide:	ext.l	d4
	divs	d1,d4
	swap	d4
	clr.w	d4
	ext.l	d5
	divs	d1,d5
	bra	.Lgo

| void cube_c2p(const u8 *chunky, u8 *tmp, u8 *p4, int ngroups, int nrows,
|               const u8 *tab)
|   chunky: 80 bytes per row (values c * 4, c < 32); tmp: word interleaved
|   planes 0-3, 160 bytes per row; p4: plane 4, 40 bytes per row; groups of
|   4 cells.  tab, indexed by two cells: long for planes 0-3, and the byte
|   for plane 4 at + 128.
GRPB = 28
	.globl	cube_c2p
cube_c2p:
	movem.l	d2-d7/a2-a5,-(sp)
	move.l	44(sp),a0
	move.l	48(sp),a3
	move.l	52(sp),a5
	move.l	56(sp),d6
	move.l	60(sp),d7
	move.l	64(sp),a2
	lea	128(a2),a4
	move.w	d6,d3			| each row is done from the right
	add.w	d3,d3
	add.w	d3,a5
	add.w	#40,d3			| p4: to the end of the next row
	move.w	d6,d2
	lsl.w	#2,d2
	add.w	d2,a0
	add.w	#80,d2			| chunky likewise
	neg.w	d6
	add.w	#20,d6
	mulu	#GRPB,d6
	subq.w	#1,d7
.Lcr:	jmp	.Lcg(pc,d6.w)
.Lcg:
	.irp	g,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0
	.irp	o,1,0
	move.w	-(a0),d1
	move.l	0(a2,d1.w),d0
	movep.l	d0,\g*8+\o(a3)
	move.b	0(a4,d1.w),-(a5)
	.endr
	.endr
	add.w	d2,a0
	add.w	d3,a5
	lea	160(a3),a3
	dbra	d7,.Lcr
	movem.l	(sp)+,d2-d7/a2-a5
	rts
