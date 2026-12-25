| u8 *mnt_code(u8 *code, const u8 *counts, const u16 *pixels, u16 *table,
|              u32 *rows, int columns)
|   makes the code that flips the pixels of each cell (31 rows per column):
|   bchg dN,offset(a1) for each, then rts
|   table: 32 words per column, where the code of each cell is (offset / 2)
|   rows: per column the rows that have pixels

	.text
	.globl	mnt_code
mnt_code:
	movem.l	d2-d7/a2-a5,-(sp)
	movem.l	44(sp),a0-a4
	move.l	64(sp),d7
	move.l	a0,a5
	subq.w	#1,d7
1:	moveq	#0,d5
	moveq	#0,d6
2:	moveq	#0,d4
	move.b	(a1)+,d4
	beq.s	5f
	move.l	a0,d0
	sub.l	a5,d0
	lsr.l	#1,d0
	move.w	d0,(a3)
	bset	d6,d5
	subq.w	#1,d4
3:	move.w	(a2)+,d0
	moveq	#7,d1
	and.w	d0,d1
	ror.w	#7,d1			| << 9
	or.w	#0x0169,d1		| bchg dN,d16(a1)
	move.w	d1,(a0)+
	lsr.w	#3,d0
	move.w	d0,(a0)+
	dbra	d4,3b
	move.w	#0x4e75,(a0)+		| rts
5:	addq.l	#2,a3
	addq.w	#1,d6
	cmp.w	#31,d6
	bne.s	2b
	addq.l	#2,a3
	move.l	d5,(a4)+
	dbra	d7,1b
	movem.l	(sp)+,d2-d7/a2-a5
	rts

| void mnt_draw(const u8 *code, const u16 *table, const u32 *rows,
|               const u32 *newc, const u32 *oldc, u8 *plane)
|   moves the text: newc/oldc are its columns (bit = row) from the new and
|   the old position on; flips the pixels of the cells that differ
COLUMNS = 237
	.globl	mnt_draw
mnt_draw:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a0		| code
	move.l	52(sp),a5		| table
	move.l	56(sp),a4		| rows
	move.l	60(sp),a2
	move.l	64(sp),a3
	move.l	68(sp),a1
	lea	.Lbit(pc),a6
	move.w	#COLUMNS-1,-(sp)
	moveq	#0,d0			| dN = N for the code; d1-d7 are
.Lcol:	move.l	(a2)+,d7		| set before the call
	move.l	(a3)+,d6
	eor.l	d6,d7			| rows that changed
	and.l	(a4)+,d7
	bne.s	.Lchg
.Lnext:	lea	64(a5),a5
	subq.w	#1,(sp)
	bpl.s	.Lcol
	addq.l	#2,sp
	movem.l	(sp)+,d2-d7/a2-a6
	rts

	| flip the cells of the rows in d7
.Lchg:	movem.l	a2-a5,-(sp)
	move.l	a5,a4
	moveq	#3,d3
	moveq	#4,d4
	moveq	#5,d5
	bra.s	4f
1:	| the next eight rows
	move.l	d7,a3
	moveq	#0,d6
	move.b	d7,d6
	beq.s	3f
2:	moveq	#0,d1
	move.b	0(a6,d6.w),d1		| 2 * lowest row
	moveq	#0,d2
	move.w	0(a4,d1.w),d2
	add.l	d2,d2
	lea	0(a0,d2.l),a5
	move.w	d6,d7
	subq.w	#1,d7
	and.w	d6,d7			| without that row
	move.w	d7,a2
	moveq	#1,d1
	moveq	#2,d2
	moveq	#6,d6
	moveq	#7,d7
	jsr	(a5)
	move.w	a2,d6
	bne.s	2b
3:	lea	16(a4),a4
	move.l	a3,d7
	lsr.l	#8,d7
4:	tst.l	d7
	bne.s	1b
	movem.l	(sp)+,a2-a5
	bra	.Lnext

	| 2 * the lowest set bit
.Lbit:	.byte	0
	.irp	h,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
	.irp	l,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
	.if	\h*16+\l
	.if	\l&1
	.byte	0
	.else
	.if	\l&2
	.byte	2
	.else
	.if	\l&4
	.byte	4
	.else
	.if	\l&8
	.byte	6
	.else
	.if	\h&1
	.byte	8
	.else
	.if	\h&2
	.byte	10
	.else
	.if	\h&4
	.byte	12
	.else
	.byte	14
	.endif
	.endif
	.endif
	.endif
	.endif
	.endif
	.endif
	.endif
	.endr
	.endr
	.balign	2
