| Vertex transform + perspective projection for the VISU engine port.
|
| The vertices of an object share many coordinates, so each different one is
| multiplied with its matrix column only once; a vertex is then the sum of
| three table entries.

	.text

| void v3_prods(const s16 *c, const u16 *nc, const struct xf *xf, s32 *tab)
|   c   : the different x, then y, then z coordinates, nc: how many of each
|   xf  : s16 m[9]  rows 0/1 premultiplied by mulx/256 and muly/256
|         s16 addx (18), addy (20), pad; s32 tx, ty (24, 28) premultiplied
|         by mulx/muly, tz (32)
|   tab : per coordinate its part of x * mulx, y * muly, z * 256
|         (the translation is in the z coordinates' parts)
	.globl	v3_prods
v3_prods:
	movem.l	d2-d7/a2-a6,-(sp)
	movem.l	48(sp),a0-a3
	moveq	#2,d7
.Lpa:	move.w	(a2),d3			| the matrix column
	move.w	6(a2),d4
	move.w	12(a2),d5
	addq.l	#2,a2
	move.w	(a1)+,d6
	subq.w	#1,d6
	bmi.s	2f
	tst.w	d7
	beq.s	3f
1:	move.w	(a0)+,d0
	move.w	d0,d1
	move.w	d0,d2
	muls	d3,d0
	asr.l	#6,d0
	muls	d4,d1
	asr.l	#6,d1
	muls	d5,d2
	asr.l	#6,d2
	move.l	d0,(a3)+
	move.l	d1,(a3)+
	move.l	d2,(a3)+
	dbra	d6,1b
2:	dbra	d7,.Lpa
	movem.l	(sp)+,d2-d7/a2-a6
	rts
3:	move.l	18(a2),a4		| (a2: 6 further than the struct)
	move.l	22(a2),a5
	move.l	26(a2),d7
	asl.l	#8,d7
	move.l	d7,a6
4:	move.w	(a0)+,d0
	move.w	d0,d1
	move.w	d0,d2
	muls	d3,d0
	asr.l	#6,d0
	add.l	a4,d0
	muls	d4,d1
	asr.l	#6,d1
	add.l	a5,d1
	muls	d5,d2
	asr.l	#6,d2
	add.l	a6,d2
	move.l	d0,(a3)+
	move.l	d1,(a3)+
	move.l	d2,(a3)+
	dbra	d6,4b
	movem.l	(sp)+,d2-d7/a2-a6
	rts

| void v3_xform(const u16 *vi, const u16 *idx, int n, const struct xf *xf,
|               struct vout *out, const s32 *tab)
|   vi  : three table offsets per vertex
|   idx : vertex numbers to transform (out is indexed by vertex number)
|   out : per vertex: s32 x*mulx, s32 y*muly, s32 z, s16 sx, s16 sy (16 bytes)
|         sx = 0x7fff when z < 64 (near plane)
	.globl	v3_xform
v3_xform:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a1
	move.l	52(sp),a4
	move.l	56(sp),d7
	move.l	60(sp),a0
	move.l	64(sp),a5
	move.l	68(sp),a3
	move.w	18(a0),-(sp)		| addx
	move.w	20(a0),d2		| addy
	subq.w	#1,d7
	bmi	9f
1:	btst	#6,0xdff002		| keep the blitter busy (v3poly.S)
	bne.s	11f
	tst.w	v3_qn
	beq.s	11f
	bsr	v3_kick
11:	move.w	(a4)+,d1		| vertex number
	move.w	d1,d0
	add.w	d0,d0
	add.w	d1,d0
	add.w	d0,d0
	movem.w	0(a1,d0.w),a0/a2/a6
	add.l	a3,a0
	add.l	a3,a2
	add.l	a3,a6
	movem.l	(a0),d3-d5
	add.l	(a2)+,d3
	add.l	(a2)+,d4
	add.l	(a2),d5
	add.l	(a6)+,d3		| x * mulx
	add.l	(a6)+,d4		| y * muly
	add.l	(a6),d5
	asr.l	#8,d5			| z
	lsl.w	#4,d1
	lea	0(a5,d1.w),a2
	movem.l	d3-d5,(a2)
	| ---- projection: sx = x*mulx / z
	moveq	#64,d6
	cmp.l	d6,d5
	blt.s	8f
	move.l	d5,d6
	cmp.l	#32767,d6
	ble.s	3f
2:	asr.l	#1,d6			| scale down while z > 32767
	asr.l	#1,d3
	asr.l	#1,d4
	cmp.l	#32767,d6
	bgt.s	2b
3:	move.l	d3,d0
	divs.w	d6,d3
	bvs.s	5f
	cmp.w	#16000,d3		| keep room for + addx
	bgt.s	5f
	cmp.w	#-16000,d3
	blt.s	5f
	add.w	(sp),d3
4:	move.l	d4,d0
	divs.w	d6,d4
	bvs.s	7f
	cmp.w	#16000,d4
	bgt.s	7f
	cmp.w	#-16000,d4
	blt.s	7f
	add.w	d2,d4
6:	swap	d3
	move.w	d4,d3
	move.l	d3,12(a2)
	dbra	d7,1b
9:	addq.l	#2,sp
	movem.l	(sp)+,d2-d7/a2-a6
	rts
8:	move.w	#0x7fff,12(a2)
	dbra	d7,1b
	bra.s	9b
5:	| quotient overflow: far outside the screen
	move.w	#16000,d3
	tst.l	d0
	bpl.s	4b
	neg.w	d3
	bra.s	4b
7:	move.w	#16000,d4
	tst.l	d0
	bpl.s	6b
	neg.w	d4
	bra.s	6b
