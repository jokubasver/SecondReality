| Mixer loops (see mixer.c): n samples of one voice, written to or added to
| a channel's ring buffer.
|
| void mix_xxx(u8 *out, int n, struct mixv *v)
|
| struct mixv:
|   0  const u8 *base   sample data at the current integer position
|   4  u32 pos          swapped fixed point: fraction in the high word,
|                       integer offset from base in the low word
|   8  u32 step         same format
|  12  const s8 *tab    volume table row: 256 bytes, ((s8)u * q + 16) >> 5
| pos is written back.
|
|   mix_copy   step 1, full volume, written     5 cycles per sample
|   mix_set1   step 1, written                 27
|   mix_add1   step 1, added                   35
|   mix_sets   step < 1, written               23 (sample repeated) or 45
|   mix_adds   step < 1, added                 27 or 49
|   mix_setf   any step, written               45
|   mix_addf   any step, added                 53

	.text

| d7 = n: jumps into 8 copies of the loop body (size bytes each)
	.macro	unroll size
	move.w	d7,d3
	neg.w	d3
	and.w	#7,d3			| samples missing in the first round
	addq.w	#7,d7
	lsr.w	#3,d7			| rounds
	subq.w	#1,d7
	bmi	9f
	mulu	#\size,d3
	jmp	1f(pc,d3.w)
	.endm

	.macro	enter
	movem.l	d2-d7/a2-a4,-(sp)
	movem.l	40(sp),d1/d7/a2		| out, n, v
	move.l	d1,a4
	move.l	(a2),a0
	move.l	12(a2),a1
	moveq	#0,d5
	.endm

	.globl	mix_copy
mix_copy:
	movem.l	4(sp),d0/d1/a0		| out, n, v
	move.l	(a0),a0
	move.l	d0,a1			| a0 = source, a1 = out
	tst.w	d1
	beq.s	9f
	move.w	a0,d0
	btst	#0,d0
	beq.s	1f
	move.b	(a0)+,(a1)+
	subq.w	#1,d1
1:	move.w	a1,d0
	btst	#0,d0
	bne.s	5f			| not the same parity: bytes
	move.w	d1,d0
	lsr.w	#5,d0
	bra.s	3f
2:	.rept	8
	move.l	(a0)+,(a1)+
	.endr
3:	dbf	d0,2b
	and.w	#31,d1
	bra.s	8f
5:	move.w	d1,d0
	lsr.w	#3,d0
	bra.s	7f
6:	.rept	8
	move.b	(a0)+,(a1)+
	.endr
7:	dbf	d0,6b
	and.w	#7,d1
	bra.s	8f
4:	move.b	(a0)+,(a1)+
8:	dbf	d1,4b
9:	rts

	.globl	mix_set1
mix_set1:
	enter
	unroll	6
1:	.rept	8
	move.b	(a0)+,d5
	move.b	(a1,d5.w),(a4)+
	.endr
	dbf	d7,1b
9:	movem.l	(sp)+,d2-d7/a2-a4
	rts

	.globl	mix_add1
mix_add1:
	enter
	unroll	8
1:	.rept	8
	move.b	(a0)+,d5
	move.b	(a1,d5.w),d6
	add.b	d6,(a4)+
	.endr
	dbf	d7,1b
9:	movem.l	(sp)+,d2-d7/a2-a4
	rts

	.globl	mix_setf
mix_setf:
	enter
	movem.l	4(a2),d0-d1
	moveq	#0,d4
	unroll	12
1:	.rept	8
	move.b	(a0,d0.w),d5
	move.b	(a1,d5.w),(a4)+
	add.l	d1,d0
	addx.w	d4,d0
	.endr
	dbf	d7,1b
9:	move.l	d0,4(a2)
	movem.l	(sp)+,d2-d7/a2-a4
	rts

	.globl	mix_addf
mix_addf:
	enter
	movem.l	4(a2),d0-d1
	moveq	#0,d4
	unroll	14
1:	.rept	8
	move.b	(a0,d0.w),d5
	move.b	(a1,d5.w),d6
	add.b	d6,(a4)+
	add.l	d1,d0
	addx.w	d4,d0
	.endr
	dbf	d7,1b
9:	move.l	d0,4(a2)
	movem.l	(sp)+,d2-d7/a2-a4
	rts

| Slower than the ring: most samples are used more than once, and only a
| new one is looked up.
	.macro	enters
	enter
	movem.l	4(a2),d0-d1
	swap	d0			| fraction
	swap	d1			| its step
	move.b	(a0)+,d5
	move.b	(a1,d5.w),d6
	.endm

	.macro	leaves
	move.l	a0,d2
	sub.l	(a2),d2
	subq.l	#1,d2
	swap	d0
	move.w	d2,d0
	move.l	d0,4(a2)
	movem.l	(sp)+,d2-d7/a2-a4
	rts
	.endm

	.globl	mix_sets
mix_sets:
	enters
	unroll	12
1:	.rept	8
	move.b	d6,(a4)+
	add.w	d1,d0
	bcc.s	2f
	move.b	(a0)+,d5
	move.b	(a1,d5.w),d6
2:
	.endr
	dbf	d7,1b
9:	leaves

	.globl	mix_adds
mix_adds:
	enters
	unroll	12
1:	.rept	8
	add.b	d6,(a4)+
	add.w	d1,d0
	bcc.s	2f
	move.b	(a0)+,d5
	move.b	(a1,d5.w),d6
2:
	.endr
	dbf	d7,1b
9:	leaves
