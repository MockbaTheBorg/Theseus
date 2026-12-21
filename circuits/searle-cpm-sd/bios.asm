; CP/M 2.2 BIOS for the Searle CP/M computer with an SD card in place of the CompactFlash card.
; SPDX-License-Identifier: AGPL-3.0-or-later
;
; The disk layout is that of Grant Searle's 128 MB CompactFlash BIOS, so the same images work: blocks of
; 512 bytes, 32 to a track; drive N starts at block N * 16384; A: has one reserved track with CCP and BDOS
; in blocks 0 to 10; P: is 2 MB, the others 8 MB. The console is port A or B of the SIO, whichever the boot
; ROM was woken on; LIST, PUNCH and READER use the other one. Characters come in by interrupts (mode 2,
; vector at FFE0h) into a buffer for each port, and RTS stops the terminal while a buffer is nearly full.
;
; The boot ROM copies this BIOS to E600h, sets sd_hc and conport (E633h and E634h), and jumps to it.

ccp:		equ	0d000h
bdos:		equ	ccp + 0806h
iobyte:		equ	3
userdrv:	equ	4
tpabuf:		equ	80h

SIOA_D:		equ	0
SIOB_D:		equ	1
SIOA_C:		equ	2
SIOB_C:		equ	3
RTS_ON:		equ	0eah			; WR5: DTR, 8 bits, transmitter on, RTS
RTS_OFF:	equ	0e8h
ROM_OFF:	equ	38h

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

; Set by the boot ROM.
sd_hc:		db	0			; nonzero: SDHC
conport:	db	0			; 0: SIO A, 1: SIO B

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
		ld	hl,sioinit
		ld	c,SIOA_C
		ld	b,sioinit_b - sioinit
		otir
		ld	c,SIOB_C
		ld	b,sioinit_end - sioinit
		ld	hl,sioinit
		otir
		ld	a,0ffh
		ld	i,a
		xor	a			; empty buffers
		ld	(bufa),a
		ld	(bufa+1),a
		ld	(bufa+2),a
		ld	(bufb),a
		ld	(bufb+1),a
		ld	(bufb+2),a
		ld	(iobyte),a
		ld	(userdrv),a
		ld	(hstact),a
		ld	(hstwrt),a
		ld	(unacnt),a
		call	print
		db	0dh, 0ah
		db	"Z80 CP/M BIOS for an SD card, Theseus"
		db	0dh, 0ah
		db	"CP/M 2.2 Copyright 1979 (c) by Digital Research"
		db	0dh, 0ah, 0
		jr	gocpm

wboot:		di
		ld	sp,stack
		ld	a,(hstwrt)		; a block that waits to be written
		or	a
		call	nz,writehst
		xor	a
		ld	(hstact),a
		ld	(unacnt),a
		ld	hl,ccp			; CCP and BDOS: blocks 0 to 10
		ld	b,11
		xor	a
reload:		push	bc
		push	hl
		ld	(sd_lba),a
		push	af
		xor	a
		ld	(sd_lba+1),a
		ld	(sd_lba+2),a
		call	sd_read
		jr	z,reloaded
		call	print
		db	0dh, 0ah
		db	"SD card read error"
		db	0dh, 0ah, 0
		halt
reloaded:	pop	af
		inc	a
		pop	hl
		ld	de,512
		add	hl,de
		pop	bc
		djnz	reload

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
		im	2
		ei
		jp	ccp

; Both ports: asynchronous, clock / 64, 8 bits, no parity, one stop bit; an interrupt for each character.
; Port B also gives the vector.
sioinit:	db	0, 18h			; reset
		db	4, 0c4h
		db	1, 18h
		db	3, 0e1h
		db	5, RTS_ON
sioinit_b:	db	2, 0e0h
sioinit_end:

print:		ex	(sp),hl
print1:		ld	a,(hl)
		inc	hl
		or	a
		jr	z,print2
		ld	c,a
		push	hl
		call	conout
		pop	hl
		jr	print1
print2:		ex	(sp),hl
		ret

; ---------------------------------------------------------------- characters

; A buffer is: count, where the next goes in, where the next comes out, then 64 characters.
rxint:		push	af
		push	bc
		push	de
		push	hl
		xor	a
		out	(SIOA_C),a
		in	a,(SIOA_C)
		rrca
		jr	nc,rxb
		in	a,(SIOA_D)
		ld	hl,bufa
		ld	c,SIOA_C
		jr	rxstore
rxb:		xor	a
		out	(SIOB_C),a
		in	a,(SIOB_C)
		rrca
		jr	nc,rxdone
		in	a,(SIOB_D)
		ld	hl,bufb
		ld	c,SIOB_C
rxstore:	ld	e,a
		ld	a,(hl)
		cp	64
		jr	nc,rxdone		; full: lost
		inc	(hl)
		cp	47
		jr	c,rxput
		ld	a,5			; nearly full: the terminal must wait
		out	(c),a
		ld	a,RTS_OFF
		out	(c),a
rxput:		inc	hl
		ld	a,(hl)
		inc	(hl)
		inc	hl
		inc	hl
		and	63
		add	a,l
		ld	l,a
		jr	nc,rxput1
		inc	h
rxput1:		ld	(hl),e
rxdone:		pop	hl
		pop	de
		pop	bc
		pop	af
		ei
		reti

; HL: the buffer and C: the control port of port A (A = 0) or B.
which:		ld	hl,bufa
		ld	c,SIOA_C
		or	a
		ret	z
		ld	hl,bufb
		inc	c
		ret

const:		ld	a,(conport)
		jr	status
readst:		ld	a,(conport)		; not part of CP/M 2.2, but cheap
		xor	1
status:		call	which
		ld	a,(hl)
		or	a
		ret	z
		ld	a,0ffh
		ret

conin:		ld	a,(conport)
		jr	getc
reader:		ld	a,(conport)
		xor	1
getc:		call	which
getc1:		ld	a,(hl)
		or	a
		jr	z,getc1
		di
		dec	(hl)
		cp	9
		jr	nc,getc2
		ld	a,5			; room again
		out	(c),a
		ld	a,RTS_ON
		out	(c),a
getc2:		inc	hl
		inc	hl
		ld	a,(hl)
		inc	(hl)
		inc	hl
		and	63
		add	a,l
		ld	l,a
		jr	nc,getc3
		inc	h
getc3:		ld	a,(hl)
		ei
		and	7fh
		ret

conout:		ld	a,(conport)
		jr	putc
list:
punch:		ld	a,(conport)
		xor	1
putc:		ld	e,c
		ld	c,SIOA_C
		add	a,c
		ld	c,a
putc1:		xor	a
		out	(c),a
		in	a,(c)
		and	4			; transmitter empty
		jr	z,putc1
		dec	c
		dec	c
		out	(c),e
		ret

listst:		ld	a,(conport)
		xor	1
		add	a,SIOA_C
		ld	c,a
		xor	a
		out	(c),a
		in	a,(c)
		and	4
		ret	z
		ld	a,0ffh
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
		jr	nz,home1
		ld	(hstact),a
home1:		ld	bc,0
settrk:		ld	(sektrk),bc
		ret

setsec:		ld	a,c
		ld	(seksec),a
		ret

setdma:		ld	(dmaadr),bc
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
		jr	rwoper

write:		xor	a
		ld	(readop),a
		ld	a,c
		ld	(wrtype),a
		cp	2			; the first record of a new block
		jr	nz,chkuna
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
		jr	z,alloc
		dec	a
		ld	(unacnt),a
		ld	a,(sekdsk)
		ld	hl,unadsk
		cp	(hl)
		jr	nz,alloc
		ld	hl,(unatrk)
		ld	de,(sektrk)
		or	a
		sbc	hl,de
		jr	nz,alloc
		ld	a,(seksec)
		ld	hl,unasec
		cp	(hl)
		jr	nz,alloc
		inc	(hl)			; the next record of this block needs no reading
		ld	a,(hl)
		cp	128
		jr	c,noovf
		ld	(hl),0
		ld	hl,(unatrk)
		inc	hl
		ld	(unatrk),hl
noovf:		xor	a
		ld	(rsflag),a
		jr	rwoper
alloc:		xor	a
		ld	(unacnt),a
		inc	a
		ld	(rsflag),a

rwoper:		xor	a
		ld	(erflag),a
		ld	a,(seksec)
		srl	a
		srl	a
		ld	(sekhst),a
		ld	hl,hstact
		ld	a,(hl)
		ld	(hl),1
		or	a
		jr	z,filhst
		ld	a,(sekdsk)
		ld	hl,hstdsk
		cp	(hl)
		jr	nz,nomatch
		ld	hl,(sektrk)
		ld	de,(hsttrk)
		or	a
		sbc	hl,de
		jr	nz,nomatch
		ld	a,(sekhst)
		ld	hl,hstsec
		cp	(hl)
		jr	z,match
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
match:		ld	a,(seksec)		; the record within the block
		and	3
		rrca				; times 128
		ld	l,a
		and	80h
		ld	e,a
		ld	a,l
		and	1
		ld	d,a
		ld	hl,hstbuf
		add	hl,de
		ld	de,(dmaadr)
		ld	bc,128
		ld	a,(readop)
		or	a
		jr	nz,rmove
		ld	a,1
		ld	(hstwrt),a
		ex	de,hl
rmove:		ldir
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
		ld	(sd_lba),hl
		ld	a,e
		and	3fh
		ld	(sd_lba+2),a
		ld	hl,hstbuf
		ret

readhst:	call	hstlba
		call	sd_read
		jr	hstdone
writehst:	call	hstlba
		call	sd_write
hstdone:	ret	z
		ld	a,1
		ld	(erflag),a
		ret

		include	"sd.asm"

; ---------------------------------------------------------------- memory

sd_lba:		ds	3
sd_slow:	ds	1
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
bufa:		ds	3 + 64
bufb:		ds	3 + 64
		ds	64
stack:
dirbuf:		ds	128
hstbuf:		ds	512
alv0:		ds	15 * 256 + 64

		ds	0ffe0h - $		; fails if the BIOS grew too big
		dw	rxint			; the vector of the SIO
