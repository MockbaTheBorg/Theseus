; CP/M 2.2 BIOS for the 8080A and 8085A computers with a CompactFlash card. SPDX-License-Identifier: AGPL-3.0-or-later
;
; The disk layout is that of Grant Searle's 128 MB CompactFlash BIOS, so the same images work: blocks of
; 512 bytes, 32 to a track; drive N starts at block N * 16384; A: has one reserved track with CCP and BDOS
; in blocks 0 to 10; P: is 2 MB, the others 8 MB. The console is the 8251A; LIST and PUNCH throw away what
; they get, and READER gives end of file.
;
; It runs on both processors, so it uses only the 8080's instructions, written with the Z80's names for z80asm.
; The boot ROM copies it to E600h and jumps to it; the first OUT to port 18h switches the ROM off.

ccp:		equ	0d000h
bdos:		equ	ccp + 0806h
iobyte:		equ	3
userdrv:	equ	4
tpabuf:		equ	80h

USART_DATA:	equ	0
USART_STATUS:	equ	1
ROM_OFF:	equ	18h

		org	0e600h

		jp	boot
wboote:		jp	wboot
		jp	const
		jp	conin
		jp	conout
		jp	list
		jp	punch
		jp	reader
		jp	home
		jp	seldsk
		jp	settrk
		jp	setsec
		jp	setdma
		jp	read
		jp	write
		jp	listst
		jp	sectran

; ---------------------------------------------------------------- disk parameters

dpbase:
		dw	0, 0, 0, 0, dirbuf, dpb0, 0, alv0
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 1
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 2
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 3
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 4
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 5
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 6
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 7
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 8
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 9
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 10
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 11
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 12
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 13
		dw	0, 0, 0, 0, dirbuf, dpb, 0, alv0 + 256 * 14
		dw	0, 0, 0, 0, dirbuf, dpblast, 0, alv0 + 256 * 15

dpb0:		dw	128			; 128-byte records per track
		db	5, 31, 1		; blocks of 4K, two extents to an entry
		dw	2043, 511		; blocks - 1, directory entries - 1
		db	0f0h, 0
		dw	0, 1			; fixed disk, one reserved track
dpb:		dw	128
		db	5, 31, 1
		dw	2047, 511
		db	0f0h, 0
		dw	0, 0
dpblast:	dw	128
		db	5, 31, 1
		dw	511, 511
		db	0f0h, 0
		dw	0, 0

; ---------------------------------------------------------------- boot

boot:		di
		ld	sp,stack
		out	(ROM_OFF),a		; RAM from 0000h up
		xor	a
		ld	(iobyte),a
		ld	(userdrv),a
		ld	(hstact),a
		ld	(hstwrt),a
		ld	(unacnt),a
		call	print
		db	0dh, 0ah
		db	"8080 CP/M BIOS for a CompactFlash card, Theseus"
		db	0dh, 0ah
		db	"CP/M 2.2 Copyright 1979 (c) by Digital Research"
		db	0dh, 0ah, 0
		jp	gocpm

wboot:		di
		ld	sp,stack
		ld	a,(hstwrt)		; a block that waits to be written
		or	a
		call	nz,writehst
		xor	a
		ld	(hstact),a
		ld	(unacnt),a
		ld	(cf_lba+1),a
		ld	(cf_lba+2),a
		ld	hl,ccp			; CCP and BDOS: blocks 0 to 10
		ld	b,11
reload:		ld	a,11
		sub	b
		ld	(cf_lba),a
		call	cf_read
		jp	z,reloaded
		call	print
		db	0dh, 0ah
		db	"CompactFlash read error"
		db	0dh, 0ah, 0
		halt
reloaded:	ld	de,512
		add	hl,de
		dec	b
		jp	nz,reload

gocpm:		ld	a,0c3h
		ld	(0),a
		ld	hl,wboote
		ld	(1),hl
		ld	(5),a
		ld	hl,bdos
		ld	(6),hl
		ld	hl,tpabuf
		ld	(dmaadr),hl
		ld	a,(userdrv)
		ld	c,a
		jp	ccp

print:		ex	(sp),hl
print1:		ld	a,(hl)
		inc	hl
		or	a
		jp	z,print2
		ld	c,a
		call	conout
		jp	print1
print2:		ex	(sp),hl
		ret

; ---------------------------------------------------------------- characters

const:		in	a,(USART_STATUS)
		and	2			; RxRDY
		ret	z
		ld	a,0ffh
		ret

conin:		in	a,(USART_STATUS)
		and	2
		jp	z,conin
		in	a,(USART_DATA)
		and	7fh
		ret

conout:		in	a,(USART_STATUS)
		and	1			; TxRDY
		jp	z,conout
		ld	a,c
		out	(USART_DATA),a
		ret

list:
punch:		ret

reader:		ld	a,1ah
		ret

listst:		ld	a,0ffh
		ret

; ---------------------------------------------------------------- disks

seldsk:		ld	hl,0
		ld	a,c
		cp	16
		ret	nc
		ld	(sekdsk),a
		ld	l,a
		add	hl,hl
		add	hl,hl
		add	hl,hl
		add	hl,hl
		ld	de,dpbase
		add	hl,de
		ret

home:		ld	a,(hstwrt)
		or	a
		jp	nz,home1
		ld	(hstact),a
home1:		ld	bc,0
settrk:		ld	h,b
		ld	l,c
		ld	(sektrk),hl
		ret

setsec:		ld	a,c
		ld	(seksec),a
		ret

setdma:		ld	h,b
		ld	l,c
		ld	(dmaadr),hl
		ret

sectran:	ld	h,b
		ld	l,c
		ret

; Blocking and deblocking of 128-byte records in 512-byte blocks, after the CP/M 2.2 Alteration Guide.
read:		xor	a
		ld	(unacnt),a
		inc	a
		ld	(readop),a
		ld	(rsflag),a
		ld	a,2			; as if unallocated
		ld	(wrtype),a
		jp	rwoper

write:		xor	a
		ld	(readop),a
		ld	a,c
		ld	(wrtype),a
		cp	2			; the first record of a new block
		jp	nz,chkuna
		ld	a,32			; records in a block
		ld	(unacnt),a
		ld	a,(sekdsk)
		ld	(unadsk),a
		ld	hl,(sektrk)
		ld	(unatrk),hl
		ld	a,(seksec)
		ld	(unasec),a
chkuna:		ld	a,(unacnt)
		or	a
		jp	z,alloc
		dec	a
		ld	(unacnt),a
		ld	a,(sekdsk)
		ld	hl,unadsk
		cp	(hl)
		jp	nz,alloc
		ld	hl,(unatrk)
		call	same_track
		jp	nz,alloc
		ld	a,(seksec)
		ld	hl,unasec
		cp	(hl)
		jp	nz,alloc
		inc	(hl)			; the next record of this block needs no reading
		ld	a,(hl)
		cp	128
		jp	c,noovf
		ld	(hl),0
		ld	hl,(unatrk)
		inc	hl
		ld	(unatrk),hl
noovf:		xor	a
		ld	(rsflag),a
		jp	rwoper
alloc:		xor	a
		ld	(unacnt),a
		inc	a
		ld	(rsflag),a

rwoper:		xor	a
		ld	(erflag),a
		ld	a,(seksec)
		or	a
		rra
		or	a
		rra
		ld	(sekhst),a
		ld	hl,hstact
		ld	a,(hl)
		ld	(hl),1
		or	a
		jp	z,filhst
		ld	a,(sekdsk)
		ld	hl,hstdsk
		cp	(hl)
		jp	nz,nomatch
		ld	hl,(hsttrk)
		call	same_track
		jp	nz,nomatch
		ld	a,(sekhst)
		ld	hl,hstsec
		cp	(hl)
		jp	z,match
nomatch:	ld	a,(hstwrt)
		or	a
		call	nz,writehst
filhst:		ld	a,(sekdsk)
		ld	(hstdsk),a
		ld	hl,(sektrk)
		ld	(hsttrk),hl
		ld	a,(sekhst)
		ld	(hstsec),a
		ld	a,(rsflag)
		or	a
		call	nz,readhst
		xor	a
		ld	(hstwrt),a
match:		ld	a,(seksec)		; the record within the block, times 128
		and	3
		rrca
		ld	l,a
		and	80h
		ld	e,a
		ld	a,l
		and	1
		ld	d,a
		ld	hl,hstbuf
		add	hl,de
		ex	de,hl			; DE: in the block
		ld	hl,(dmaadr)
		ld	a,(readop)
		or	a
		jp	z,wmove
		ex	de,hl			; a read: from the block to the DMA address
		jp	move
wmove:		ld	a,1
		ld	(hstwrt),a
move:		ld	b,128			; from HL to DE
move1:		ld	a,(hl)
		ld	(de),a
		inc	hl
		inc	de
		dec	b
		jp	nz,move1
		ld	a,(wrtype)
		cp	1			; to the directory: write it now
		ld	a,(erflag)
		ret	nz
		ld	a,(readop)
		or	a
		ld	a,(erflag)
		ret	nz
		xor	a
		ld	(hstwrt),a
		call	writehst
		ld	a,(erflag)
		ret

; Z when HL is sektrk.
same_track:	ex	de,hl
		ld	hl,(sektrk)
		ld	a,l
		cp	e
		ret	nz
		ld	a,h
		cp	d
		ret

; Block of hstdsk, hsttrk and hstsec: disk * 16384 + track * 32 + sector.
hstlba:		ld	hl,(hsttrk)
		add	hl,hl
		add	hl,hl
		add	hl,hl
		add	hl,hl
		add	hl,hl
		ld	a,(hstsec)
		or	l
		ld	l,a
		ld	a,(hstdsk)
		rrca
		rrca
		ld	e,a
		and	0c0h
		or	h
		ld	h,a
		ld	(cf_lba),hl
		ld	a,e
		and	3fh
		ld	(cf_lba+2),a
		ld	hl,hstbuf
		ret

readhst:	call	hstlba
		call	cf_read
		jp	hstdone
writehst:	call	hstlba
		call	cf_write
hstdone:	ret	z
		ld	a,1
		ld	(erflag),a
		ret

		include	"cf.asm"

; ---------------------------------------------------------------- memory

cf_lba:		ds	3
sekdsk:		ds	1
sektrk:		ds	2
seksec:		ds	1
sekhst:		ds	1
hstdsk:		ds	1
hsttrk:		ds	2
hstsec:		ds	1
hstact:		ds	1
hstwrt:		ds	1
unacnt:		ds	1
unadsk:		ds	1
unatrk:		ds	2
unasec:		ds	1
erflag:		ds	1
rsflag:		ds	1
readop:		ds	1
wrtype:		ds	1
dmaadr:		ds	2
		ds	64
stack:
dirbuf:		ds	128
hstbuf:		ds	512
alv0:		ds	15 * 256 + 64
