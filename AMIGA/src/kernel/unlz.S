| 68000 decoder for the "LZ1" format of tools/lzpack.c (see src/common/unlz.h)
|
| unsigned int unlz_asm(const void *packed, void *dest)
|   d7 = bit buffer (bits are taken from bit 7 with add.b), a5 = end pointer
|   a0 = source, a1 = destination, d4 = last offset, d6 = 16
|
| Made for speed: short numbers and short copies are most of the work, so
| the numbers are read with straight code and the copies are unrolled.

	.text
	.globl	unlz_asm

| the next bit in the X and C flags
.macro	GETBIT
	add.b	d7,d7
	bne.s	.Lb\@
	move.b	(a0)+,d7
	addx.b	d7,d7
.Lb\@:
.endm

| Elias gamma number of at least 2 whose first bit has been read, into d0:
| n zeros in all, a one, n more bits
.macro	GAMMAREST
	GETBIT
	bcs.s	.Lg1\@
	GETBIT
	bcs.s	.Lg2\@
	bsr	gamma3
	bra.s	.Lg0\@
.Lg2\@:	moveq	#1,d0
	GETBIT
	addx.l	d0,d0
	bra.s	.Lg1b\@
.Lg1\@:	moveq	#1,d0
.Lg1b\@: GETBIT
	addx.l	d0,d0
.Lg0\@:
.endm

gamma3:	moveq	#1,d1			| (three zeros have been read)
.Lgz:	addq.w	#1,d1
	GETBIT
	bcc.s	.Lgz
	moveq	#1,d0
.Lgv:	GETBIT
	addx.l	d0,d0
	dbra	d1,.Lgv
	rts

unlz_asm:
	movem.l	d2-d7/a2-a5,-(sp)
	move.l	44(sp),a0		| packed
	move.l	48(sp),a1		| dest
	move.l	a1,a2			| start (for delta filter)
	move.l	(a0)+,d5		| bit 31 = delta flag
	move.l	d5,d0
	and.l	#0x7fffffff,d0
	beq	.Ldone
	lea	(a1,d0.l),a5		| end pointer
	move.b	#0x80,d7		| empty bit buffer (marker bit)
	moveq	#1,d4
	moveq	#16,d6

.Llit:	GETBIT				| literals: how many
	bcc.s	.Llitn
	move.b	(a0)+,(a1)+
	bra.s	.Llitend
.Llitn:	GAMMAREST
	moveq	#15,d1			| the odd ones first, then 16 at a time
	and.w	d0,d1
	eor.w	d1,d0
	add.w	d1,d1
	neg.w	d1
	jmp	.Ll16(pc,d1.w)
.Ll0:	.rept	16
	move.b	(a0)+,(a1)+
	.endr
.Ll16:	sub.l	d6,d0
	bpl.s	.Ll0
.Llitend:
	cmp.l	a5,a1
	bcc	.Lend
	GETBIT
	bcs.s	.Lnew
	move.l	a1,a3			| repeat offset
	sub.l	d4,a3
	GETBIT
	bcc.s	.Lrepn
	move.b	(a3)+,(a1)+		| one byte
	bra	.Lmatend
.Lrepn:	GAMMAREST
	bra	.Lcopy

.Lnew:	moveq	#0,d4			| new offset: upper byte + 1, lower byte
	GETBIT
	bcs.s	.Lnear
	GAMMAREST
	subq.w	#1,d0
	move.b	d0,-(sp)
	move.w	(sp)+,d4
.Lnear:	move.b	(a0)+,d4
	addq.l	#1,d4
	move.l	a1,a3
	sub.l	d4,a3
	GETBIT				| length - 1
	bcc.s	.Lnewn
	move.b	(a3)+,(a1)+
	move.b	(a3)+,(a1)+
	bra.s	.Lmatend
.Lnewn:	GAMMAREST
	addq.l	#1,d0

.Lcopy:	moveq	#24,d1			| d0 (2 or more) bytes from a3
	cmp.l	d1,d0
	bcc.s	.Llong
.Lbytes:
	moveq	#15,d1
	and.w	d0,d1
	eor.w	d1,d0
	add.w	d1,d1
	neg.w	d1
	jmp	.Lc16(pc,d1.w)
.Lc0:	.rept	16
	move.b	(a3)+,(a1)+
	.endr
.Lc16:	sub.l	d6,d0
	bpl.s	.Lc0
.Lmatend:
	cmp.l	a5,a1
	bcc	.Lend
	GETBIT
	bcs	.Lnew
	bra	.Llit

.Llong:	btst	#0,d4			| many: by long words if that is possible
	bne.s	.Lodd
	cmp.w	#2,d4
	beq.s	.Lbytes
.Lwords:
	move.w	a1,d1
	btst	#0,d1
	beq.s	.Leven
	move.b	(a3)+,(a1)+
	subq.l	#1,d0
.Leven:	sub.l	d6,d0
.Ll4:	move.l	(a3)+,(a1)+
	move.l	(a3)+,(a1)+
	move.l	(a3)+,(a1)+
	move.l	(a3)+,(a1)+
	sub.l	d6,d0
	bpl.s	.Ll4
	add.l	d6,d0
	bne.s	.Lbytes
	bra.s	.Lmatend
.Lodd:	cmp.w	#1,d4			| a run of one byte: four of them, then
	bne.s	.Lbytes			| from those
	move.b	(a3)+,d1
	move.b	d1,(a1)+
	move.b	d1,(a1)+
	move.b	d1,(a1)+
	move.b	d1,(a1)+
	subq.l	#4,d0
	bra.s	.Lwords

.Lend:	tst.l	d5
	bpl.s	.Ldone
	moveq	#0,d0			| byte delta filter
.Ldl:	add.b	(a2),d0
	move.b	d0,(a2)+
	cmp.l	a5,a2
	blo.s	.Ldl
.Ldone:	move.l	a1,d0
	sub.l	48(sp),d0
	movem.l	(sp)+,d2-d7/a2-a5
	rts
