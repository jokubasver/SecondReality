| LENS/ZOOM inner loops.
|
| The lens writes a "word interleaved" buffer: for every 16 pixels, one word of
| each of the 4 planes in a row (movep.l writes the plane bytes at stride 2).
| The blitter then pulls out each plane with a width 1 blit (A modulo 6).
|
| Tables: 16 longs per cell position, plane 0 in the high byte, index c*4.
| a2 points 128 bytes into the table block.
|
| The zoomer copies texels that have their four pixels for plane 0 in the
| highest four bits, those for plane 1 in the next and so on.

	.text

| void lens_run(const u8 *src, const u16 *code, const u16 *rows, const u8 *tab, u8 *tmp, int nrows)
|   calls the generated row routines; tmp points at the first row's output;
|   tab: 128 bytes into the first of 3 tables of 256 bytes (lens zones)
	.globl	lens_run
lens_run:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a0
	move.l	52(sp),a5
	move.l	56(sp),a1
	move.l	60(sp),a2
	lea	256(a2),a4
	lea	512(a2),a6
	move.l	64(sp),a3
	move.l	68(sp),d7
	subq.w	#1,d7
	bmi.s	.Lrend
	moveq	#0,d1
.Lrr:	moveq	#0,d2
	move.w	(a1)+,d2
	add.l	a5,d2
	pea	1f(pc)
	move.l	d2,-(sp)
	rts				| to the row's code
1:
	lea	80(a3),a3
	dbra	d7,.Lrr
.Lrend:	movem.l	(sp)+,d2-d7/a2-a6
	rts

| void zoom_patch(u32 u, u32 v, u32 du, u32 dv, u16 umask, u16 vmask)
|   The zoomer's rows are all the same walk through the texture from
|   different places: writes the offsets of the 80 cells into zoom_code.
|   u, v: byte offsets of the first cell, upper word = fraction; du, dv: per
|   cell; the masks take the parts of the offset out of them.
	.globl	zoom_patch
zoom_patch:
	movem.l	d2-d7/a2,-(sp)
	movem.l	32(sp),d2-d3/a1-a2
	movem.l	48(sp),d5-d6
	move.l	a1,d4
	moveq	#0,d7
	lea	zoom_code+2(pc),a0
	lea	80*4(a0),a1
.Lzp:	.rept	4
	move.w	d2,d0
	and.w	d5,d0
	move.w	d3,d1
	and.w	d6,d1
	add.w	d0,d1
	move.w	d1,(a0)+
	addq.l	#2,a0
	add.l	d4,d2
	addx.w	d7,d2
	add.l	a2,d3
	addx.w	d7,d3
	.endr
	cmp.l	a1,a0
	bcs.s	.Lzp
	movem.l	(sp)+,d2-d7/a2
	rts

| void zoom_rows(const struct zoom_rows *z, u16 *to, int rows)
|   struct zoom_rows { u32 u, v;  the first row's middle, 16.16 texels
|                      s32 du1, dv1, du2, dv2;  to the next row, turn about
|                      const u16 *tex; u16 umask, vmask, shift; }
|   copies 80 texels (words) per row, tex + (v & vmask << shift) + (u * 2 &
|   umask) + the offsets in zoom_code
	.globl	zoom_rows
zoom_rows:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a0
	move.l	52(sp),a1
	move.l	56(sp),d7
	subq.w	#1,d7
	movem.l	(a0)+,d0-d1/a2-a6
	movem.w	(a0)+,d4-d6
	exg	a3,a4			| a2 = du1, a3 = du2, a4 = dv1, a5 = dv2
.Lzr:	swap	d0
	swap	d1
	move.w	d1,d2
	and.w	d5,d2
	ext.l	d2
	lsl.l	d6,d2
	move.w	d0,d3
	add.w	d3,d3
	and.w	d4,d3
	lea	0(a6,d2.l),a0
	add.w	d3,a0
	swap	d0
	swap	d1
zoom_code:
	.rept	80
	.word	0x32e8,0		| move.w x(a0),(a1)+
	.endr
	add.l	a2,d0
	add.l	a4,d1
	exg	a2,a3
	exg	a4,a5
	dbra	d7,.Lzr
	movem.l	(sp)+,d2-d7/a2-a6
	rts

| void zoom_texels(const u8 *from, u16 *to, const u16 *tab, int n)
|   n (a multiple of 8) pixels (c * 4) to texels
	.globl	zoom_texels
zoom_texels:
	movem.l	d2/a2,-(sp)
	movem.l	12(sp),a0-a2
	move.l	24(sp),d2
	lsr.w	#3,d2
	subq.w	#1,d2
	moveq	#0,d0
1:	.rept	8
	move.b	(a0)+,d0
	move.w	0(a2,d0.w),(a1)+
	.endr
	dbra	d2,1b
	movem.l	(sp)+,d2/a2
	rts
