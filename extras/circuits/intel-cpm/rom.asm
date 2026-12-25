; Boot ROM of the 8080A and 8085A computers with a CompactFlash card. SPDX-License-Identifier: AGPL-3.0-or-later
;
; It sets up the 8251A, says which processor it runs on, starts the card, loads CCP and BDOS from blocks 0 to
; 10 to D000h, copies the BIOS (bios.bin, assembled for E600h) out of the ROM and starts it. The BIOS switches
; the ROM off. Card images are made on the PC with ../searle-cpm-sd/mkimage.py.
;
; It uses only the 8080's instructions, written with the Z80's names for z80asm. RIM is the byte 20h, which the
; 8080 takes as a NOP: that tells the two apart.

ccp:		equ	0d000h
bios:		equ	0e600h

		org	0
		ld	sp,0c000h		; below CP/M
		xor	a			; three zeros and an internal reset: a known state, whatever came before
		out	(1),a
		out	(1),a
		out	(1),a
		ld	a,40h
		out	(1),a
		ld	a,4eh			; mode: clock divided by 16, 8 data bits, no parity, 1 stop bit
		out	(1),a
		ld	a,37h			; command: RTS and DTR low, errors cleared, receiver and transmitter on
		out	(1),a
		ld	hl,hello
		call	print
		ld	a,55h
		db	20h			; RIM on the 8085A, which never gives 55h after a reset; nothing on the 8080A
		cp	55h
		ld	hl,i8080
		jp	z,which
		ld	hl,i8085
which:		call	print
		call	cf_init
		xor	a
		ld	(cf_lba+1),a
		ld	(cf_lba+2),a
		ld	hl,ccp
		ld	b,11
load:		ld	a,11
		sub	b
		ld	(cf_lba),a
		call	cf_read
		jp	nz,failed
		ld	de,512
		add	hl,de
		dec	b
		jp	nz,load
		ld	hl,image		; the BIOS
		ld	de,bios
		ld	bc,image_end - image
copy:		ld	a,(hl)
		ld	(de),a
		inc	hl
		inc	de
		dec	bc
		ld	a,b
		or	c
		jp	nz,copy
		jp	bios

failed:		ld	hl,error
		call	print
		halt

print:		ld	a,(hl)
		or	a
		ret	z
		push	af
print1:		in	a,(1)			; TxRDY
		and	1
		jp	z,print1
		pop	af
		out	(0),a
		inc	hl
		jp	print

		include	"cf.asm"

hello:		db	0dh, 0ah
		db	"Boot ROM of Theseus, on an "
		db	0
i8080:		db	"8080A"
		db	0dh, 0ah, 0
i8085:		db	"8085A"
		db	0dh, 0ah, 0
error:		db	"CompactFlash read error"
		db	0dh, 0ah, 0

image:		incbin	"bios.bin"
image_end:

cf_lba:		equ	0c000h			; in RAM
