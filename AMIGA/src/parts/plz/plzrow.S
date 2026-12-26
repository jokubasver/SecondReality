| PLZPART copper plasma: rows of cells from the prepared wave textures.
|
| void plz_rows(const struct rows *r)
|   struct rows { const u8 *k1, *k2, *l1, *l2; const u16 *palk, *pall;
|                 u8 *cop; const s16 *tk, *tl; int n; }
|   Draws every second row, n of them.  A cell is
|     palk[k1[x] + k2[x]] + pall[l1[x] + l2[x]]    (byte offsets)
|   k1, l1: rows of the first texture, the next row is at + STRIDE1 - 1;
|   k2 + *tk++, l2 + *tl++: rows of the second one, the next is at + STRIDE2.
|   cop: first line; a row is two lines (cell x's colour word is at 4x + 10,
|   after the WAIT, the MOVE to BPL1DAT and the register word).

	.include "plz_sizes.i"
LSLOT = 176

	.text
	.globl	plz_rows
plz_rows:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a1
	move.l	36(a1),d3		| n
	subq.w	#1,d3
	move.l	32(a1),-(sp)		| tl
	move.l	28(a1),-(sp)		| tk
	move.l	(a1)+,a0
	move.l	(a1)+,d5
	move.l	(a1)+,a2
	move.l	(a1)+,d6
	movem.l	(a1),a4-a6
	move.w	#STRIDE1-41,d2
	move.l	#STRIDE2,d4
.Lrow:	move.l	(sp),a3
	move.l	d5,a1
	add.w	(a3)+,a1
	move.l	a3,(sp)
	move.l	4(sp),a3
	move.w	(a3)+,d0
	move.l	a3,4(sp)
	move.l	d6,a3
	add.w	d0,a3
	add.l	d4,d5
	add.l	d4,d6
	moveq	#0,d0
	.set	x,0
	.rept	40
	move.b	(a0)+,d0
	add.b	(a1)+,d0
	move.w	0(a4,d0.w),d1
	move.b	(a2)+,d0
	add.b	(a3)+,d0
	add.w	0(a5,d0.w),d1
	move.w	d1,(4*x+10)(a6)
	move.w	d1,(4*x+10+LSLOT)(a6)
	.set	x,x+1
	.endr
	add.w	d2,a0
	add.w	d2,a2
	lea	4*LSLOT(a6),a6
	dbra	d3,.Lrow
	addq.l	#8,sp
	movem.l	(sp)+,d2-d7/a2-a6
	rts

| void plz_tex(u8 *dst, const u8 *wave, const u16 *off, int cols, int stride,
|              int chunks)
|   column by column, 16 rows per chunk: row r of a column is
|   wave[off + astep * r]; TEXROWS: how many bytes of the wave a row is on
|   (the same for all; 4096 bytes on, it is the same again)
	.macro	TEX name, astep, stride
	.globl	\name
\name:
	movem.l	d2-d5/a2-a3,-(sp)
	move.l	28(sp),a0
	move.l	32(sp),d1
	move.l	36(sp),a2
	move.l	40(sp),d2
	move.l	44(sp),d3
1:	move.l	a0,a1
	addq.l	#1,a0
	moveq	#0,d0
	move.w	(a2)+,d0
	move.l	d3,d4
2:	move.l	d1,a3
	add.w	d0,a3
	.set	r,0
	.rept	16
	move.b	(r*\astep)&4095(a3),r*\stride(a1)
	.set	r,r+1
	.endr
	lea	16*\stride(a1),a1
	add.w	#(16*\astep)&4095,d0
	and.w	#4095,d0
	subq.l	#1,d4
	bne.s	2b
	subq.l	#1,d2
	bne.s	1b
	movem.l	(sp)+,d2-d5/a2-a3
	rts
	.endm

	TEX	plz_tex1, 16, STRIDE1
	TEX	plz_tex2, 16, STRIDE2
