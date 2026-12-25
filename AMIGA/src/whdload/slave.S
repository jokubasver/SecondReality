| WHDLoad slave for the Amiga port of Second Reality.
|
| Loads the disk images (disk.1, disk.2; disk.3 = EXTRA_SIZE bytes of files
| only used here) into ExpMem, copies the kernel to
| its link address 0x400 and starts it at its WHDLoad entry (0x408) with
| a0 = disk images, a1 = resload, d0 = quit key.  The kernel then reads its
| files from memory instead of the floppy drive.  Fully PC relative.

	.equ	ADF_SIZE, 901120
	.equ	FASTPOOL, 0x58000		| after the images: a fast copy of the music bank
	.equ	FASTPART, 0x60000		| then: a part's code and tables (Fast RAM option)
	.equ	resload_Abort, 4
	.equ	resload_SetCACR, 16
	.equ	resload_FlushCache, 32
	.equ	resload_DiskLoad, 40
	.equ	resload_Control, 52
	.equ	WHDLTAG_CUSTOM1_GET, 0x88000007	| TAG_USER+$8000000 + 7 (whdload.i)
	.equ	WHDLTAG_CUSTOM2_GET, 0x88000008

	.text
base:
	moveq	#-1,d0			| ws_Security
	rts
	.ascii	"WHDLOADS"		| ws_ID
	.word	17			| ws_Version (ws_config)
	.word	3			| ws_Flags: WHDLF_Disk | WHDLF_NoError
	.long	0x100000		| ws_BaseMemSize: 1 MB chip
	.long	0			| ws_ExecInstall
	.word	start-base		| ws_GameLoader
	.word	0			| ws_CurrentDir
	.word	0			| ws_DontCache
	.byte	0			| ws_keydebug
keyexit:
	.byte	0x59			| ws_keyexit: F10
expmem:	.long	2*ADF_SIZE+EXTRA_SIZE+FASTPOOL+FASTPART	| ws_ExpMem (address after install)
	.word	name-base		| ws_name
	.word	copy-base		| ws_copy
	.word	info-base		| ws_info
	.word	0			| ws_kickname
	.long	0			| ws_kicksize
	.word	0			| ws_kickcrc
	.word	config-base		| ws_config: settings in the WHDLoad window

config:	.ascii	"C1:L:Music:4 voices (Paula),8 voices 16.5 kHz (fast CPU),8 voices 8.3 kHz"
	.ascii	";C2:B:Effects in Fast RAM (accelerators)"
	.byte	0

name:	.asciz	"Second Reality (Amiga OCS port)"
copy:	.asciz	"1993 Future Crew"
info:	.ascii	"Amiga port by Claude"
	.byte	10
	.ascii	"Quit with F10"
	.byte	10
	.ascii	"8 voices and Fast RAM: for accelerators"
	.byte	0
	.even

start:
	move.l	a0,a2			| resload
	move.l	expmem(pc),a3
	moveq	#0,d0
	move.l	#ADF_SIZE,d1
	moveq	#1,d2
	move.l	a3,a0
	jsr	resload_DiskLoad(a2)
	moveq	#0,d0
	move.l	#ADF_SIZE,d1
	moveq	#2,d2
	move.l	a3,a0
	add.l	#ADF_SIZE,a0
	jsr	resload_DiskLoad(a2)
	moveq	#0,d0
	move.l	#EXTRA_SIZE,d1
	moveq	#3,d2
	move.l	a3,a0
	add.l	#2*ADF_SIZE,a0
	jsr	resload_DiskLoad(a2)
	| kernel image: disk 1 offset 1024 -> 0x400 (up to the stack area)
	lea	1024(a3),a0
	move.l	#0x400,a1
	move.w	#(0xa800-0x400)/4-1,d0
1:	move.l	(a0)+,(a1)+
	dbf	d0,1b
	jsr	resload_FlushCache(a2)
	| instruction cache on (WHDLoad starts with the caches off for BaseMem;
	| the data cache stays off: the blitter and disk DMA write chip memory
	| behind its back)
	moveq	#1,d0			| CACRF_EnableI
	move.l	d0,d1
	jsr	resload_SetCACR(a2)
	lea	tags(pc),a0
	jsr	resload_Control(a2)
	move.l	a3,a0
	move.l	a2,a1
	moveq	#0,d0
	move.b	keyexit(pc),d0
	move.l	custom1(pc),d1		| CUSTOM1 tooltype: music option
	move.l	custom2(pc),d2		| CUSTOM2: effects in fast memory
	jmp	0x408

	.balign	4
tags:	.long	WHDLTAG_CUSTOM1_GET
custom1: .long	0
	.long	WHDLTAG_CUSTOM2_GET
custom2: .long	0
	.long	0			| TAG_DONE
