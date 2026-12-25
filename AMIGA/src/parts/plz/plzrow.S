| PLZPART copper plasma: one row (two display lines) of the two plasmas.
|
| void plz_k(const u16 *p1, const s16 *ta, u16 *buf, const s16 *tb,
|            const u16 *p2, const u16 *pal)
| void plz_l(const u16 *p1, const s16 *ta, u16 *cop, const u16 *buf,
|            const s16 *tb, const u16 *p2, const u16 *pal)
|   (argument order = address register order for movem)
|   value = p1[ta[-8x]] + p2[tb[96x]] (byte offsets), colour = pal[value]
|   for the 40 cells x of the row.  The palettes hold half colours: plz_k
|   leaves the first half in buf, plz_l adds the second and stores the sum
|   in the copper line at cop (cell x's colour word is at 4x + 6, after the
|   WAIT and the register word) and in the next line, LSLOT bytes on.
|   (The displayed list never holds half a colour.)

	.equ	LSLOT,172

	.macro	VALUE
	move.w	-16*x(a1),d0
	move.w	0(a0,d0.w),d2
	move.w	192*x(a4),d1
	add.w	0(a5,d1.w),d2
	.endm

	.text
	.globl	plz_k
plz_k:
	movem.l	d2/a2-a6,-(sp)
	movem.l	28(sp),a0-a1/a3-a6
	.set	x,0
	.rept	40
	VALUE
	move.w	0(a6,d2.w),(a3)+
	.set	x,x+1
	.endr
	movem.l	(sp)+,d2/a2-a6
	rts

	.globl	plz_l
plz_l:
	movem.l	d2/a2-a6,-(sp)
	movem.l	28(sp),a0-a6
	.set	x,0
	.rept	40
	VALUE
	move.w	(a3)+,d0
	add.w	0(a6,d2.w),d0
	move.w	d0,(4*x+6)(a2)
	move.w	d0,(4*x+6+LSLOT)(a2)
	.set	x,x+1
	.endr
	movem.l	(sp)+,d2/a2-a6
	rts
