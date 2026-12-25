| RAYSCRL: the sword's reflections.
|
| void water_step(const struct row *rows, u8 *mid)
|   One step of the sword (a pixel).  Per row of the scroll buffer:
|   struct row { u16 *edge, *end;    the places where the strip's colour
|                                    changes that show in this row
|                const u16 *tab;     by a place's first word: where the code
|                                    of the pixel it is at now begins
|                u8 *code; }
|   Behind the last row edge is 0.
|
|   A pixel of the scroll buffer has code that flips one bitplane at the
|   screen pixels it shows at (from a1 on), and code that flips the
|   background's bits there in all planes (from a6, the middle of the
|   screen); both jump to a2 at the end.  A place is (column * 4, offset of
|   its handler), and a handler flips the planes that change.

PL = 8000

	.text
	.globl	water_step
water_step:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a0
	move.l	52(sp),a6
	moveq	#1,d0
	moveq	#2,d1
	moveq	#4,d2
	moveq	#8,d3
	moveq	#16,d4
	moveq	#32,d5
	moveq	#64,d6
	move.w	#128,d7
.Lrow:	move.l	(a0)+,a4
	cmp.w	#0,a4
	beq.s	.Ldone
	move.l	(a0)+,a1
	movem.l	(a0)+,a3/a5
	cmp.l	a4,a1
	beq.s	.Lrow
	move.l	a0,-(sp)
	move.l	a1,-(sp)
	move.w	2(a1),-(sp)
	move.w	#.Lend-handlers,2(a1)	| ends the row
.Lnext:	move.w	(a4)+,a1
	move.w	(a4)+,a0
	jmp	handlers(pc,a0.w)
.Ldone:	movem.l	(sp)+,d2-d7/a2-a6
	rts

handlers:
.Lend:	move.w	(sp)+,d7
	move.l	(sp)+,a1
	move.w	d7,2(a1)
	move.w	#128,d7
	move.l	(sp)+,a0
	bra.s	.Lrow

	| flips the planes of \c at the pixel a0
	.macro	FLIP c
	.set	todo,\c
	.irp	p,0,1,2,3,4
	.if	(todo>>\p)&1
	.set	todo,todo&~(1<<\p)
	lea	(\p*PL-5*PL/2)(a6),a1
	.if	todo
	lea	1f(pc),a2
	.else
	lea	.Lnext(pc),a2
	.endif
	jmp	(a0)
1:
	.endif
	.endr
	.endm

	.irp	c,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
.Ls\c:	move.w	0(a3,a1.w),a0
	add.l	a5,a0
	FLIP	\c
.Lb\c:	move.w	2(a3,a1.w),a0
	add.l	a5,a0
	lea	.Ls\c(pc),a2
	jmp	(a0)
	.endr

	.section .rodata
	.globl	water_handlers
water_handlers:
	.word	0
	.irp	c,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	.word	.Ls\c-handlers
	.endr
	.word	0
	.irp	c,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	.word	.Lb\c-handlers
	.endr
