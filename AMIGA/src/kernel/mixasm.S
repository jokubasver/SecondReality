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
|  12  const s8 *tab    volume table row: 256 bytes; the two of a word are the
|                       same, so that it can be added to two samples at once
| pos is written back.
|
|   mix_copy   step 1, full volume, written     5 cycles per sample
|   mix_set1   step 1, written                 27
|   mix_add1   step 1, added                   35
|   mix_sets   step < 1, written               23 (sample repeated) or 45
|   mix_adds   step < 1, added                 27 or 49
|   mix_setf   any step, written               41
|   mix_addf   any step, added                 49
|
| Two voices at once (all but v's sample at even addresses, n even; a carry
| from one sample to the one before it does no harm):
|
| void mix_pair(u8 *out, int n, struct mixv *v, const u8 *lead)
|   the lead voice as it is and v at half the rate (v's step is for
|   two samples)                                28
| void mix_two(u8 *out, int n, const u8 *a, const u8 *b)
|   both at the ring's rate and full volume     10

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

| any step: d1 fraction, d2 its step, d6 position, d4 its step
	.macro	enterf
	movem.l	4(a2),d1-d2
	move.w	d1,d6
	move.w	d2,d4
	swap	d1
	swap	d2
	.endm

	.macro	leavef
	swap	d1
	move.w	d6,d1
	move.l	d1,4(a2)
	movem.l	(sp)+,d2-d7/a2-a4
	rts
	.endm

	.globl	mix_setf
mix_setf:
	enter
	enterf
	unroll	12
1:	.rept	8
	move.b	(a0,d6.w),d5
	move.b	(a1,d5.w),(a4)+
	add.w	d2,d1
	addx.w	d4,d6
	.endr
	dbf	d7,1b
9:	leavef

	.globl	mix_addf
mix_addf:
	enter
	enterf
	unroll	14
1:	.rept	8
	move.b	(a0,d6.w),d5
	move.b	(a1,d5.w),d0
	add.b	d0,(a4)+
	add.w	d2,d1
	addx.w	d4,d6
	.endr
	dbf	d7,1b
9:	leavef

	.globl	mix_pair
mix_pair:
	enter
	enterf
	move.l	52(sp),a3		| lead
	lsr.w	#1,d7
	move.w	d7,d3
	neg.w	d3
	and.w	#7,d3
	mulu	#18,d3
	move.w	d3,a2
	move.w	#254,d3			| (the table has words)
	addq.w	#7,d7
	lsr.w	#3,d7
	subq.w	#1,d7
	bmi	9f
	jmp	1f(pc,a2.w)
1:	.rept	8
	move.w	(a3)+,d0
	move.b	(a0,d6.w),d5
	and.w	d3,d5
	add.w	(a1,d5.w),d0
	move.w	d0,(a4)+
	add.w	d2,d1
	addx.w	d4,d6
	.endr
	dbf	d7,1b
9:	movem.l	(sp)+,d2-d7/a2-a4
	rts

	.globl	mix_two
mix_two:
	movem.l	d2-d7/a2-a4,-(sp)
	movem.l	40(sp),d1/d7/a0/a1	| out, n, a, b
	move.l	d1,a4
	move.w	d7,d2
	lsr.w	#2,d7
	unroll	6
1:	.rept	8
	move.l	(a0)+,d0
	add.l	(a1)+,d0
	move.l	d0,(a4)+
	.endr
	dbf	d7,1b
9:	btst	#1,d2
	beq.s	2f
	move.w	(a0)+,d0
	add.w	(a1)+,d0
	move.w	d0,(a4)+
2:	movem.l	(sp)+,d2-d7/a2-a4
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
