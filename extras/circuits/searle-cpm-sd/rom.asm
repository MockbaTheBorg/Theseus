; Boot ROM of the Searle CP/M computer with an SD card. SPDX-License-Identifier: AGPL-3.0-or-later
;
; It wakes both ports of the SIO, waits for a space on either, which becomes the console, starts the SD card,
; loads CCP and BDOS from blocks 0 to 10 to D000h, copies the BIOS (bios.bin, assembled for E600h) out of
; the ROM and starts it. The BIOS switches the ROM off. This ROM is not Grant Searle's: it has no monitor
; and no BASIC, and it never needs a disk prepared through the terminal, as card images are made on the PC.

SIOA_D:		equ	0
SIOB_D:		equ	1
SIOA_C:		equ	2
SIOB_C:		equ	3

ccp:		equ	0d000h
bios:		equ	0e600h
bios_hc:	equ	bios + 51		; where the BIOS keeps sd_hc and conport
bios_con:	equ	bios + 52
ram:		equ	0c000h			; below CP/M: the stack and the variables of this ROM

		org	0
		di
		ld	sp,ram
		jp	start

		ds	38h - $		; nothing should interrupt, but just in case
		ei
		reti

		ds	66h - $
		retn

start:		ld	hl,sioinit		; both ports polled: the BIOS sets interrupts up itself
		ld	bc,(sioinit_end - sioinit) * 256 + SIOA_C
		otir
		ld	hl,sioinit
		ld	bc,(sioinit_end - sioinit) * 256 + SIOB_C
		otir
		xor	a
		ld	(console),a
		call	both
		db	0ch
		db	"Z80 SBC with an SD card, Theseus boot ROM"
		db	0dh, 0ah
		db	"Press [SPACE] to activate console"
		db	0dh, 0ah, 0
wake:		xor	a
		out	(SIOA_C),a
		in	a,(SIOA_C)
		rrca
		jr	nc,wakeb
		in	a,(SIOA_D)
		cp	' '
		jr	nz,wakeb
		xor	a
		jr	woken
wakeb:		xor	a
		out	(SIOB_C),a
		in	a,(SIOB_C)
		rrca
		jr	nc,wake
		in	a,(SIOB_D)
		cp	' '
		jr	nz,wake
		ld	a,1
woken:		ld	(console),a

boot:		call	print
		db	0dh, 0ah
		db	"Starting the SD card... "
		db	0
		call	sd_init
		jr	z,loadcpm
		add	a,'0'
		ld	(errnum),a
		call	print
		db	"no card, error "
		db	0
		ld	a,(errnum)
		ld	c,a
		call	putc
		call	print
		db	0dh, 0ah
		db	"Press a key to try again"
		db	0dh, 0ah, 0
		call	getc
		jp	boot

loadcpm:	call	print
		db	"loading CP/M"
		db	0dh, 0ah, 0
		ld	hl,ccp
		xor	a
		ld	b,11
loadblk:	push	bc
		ld	(sd_lba),a
		push	af
		xor	a
		ld	(sd_lba+1),a
		ld	(sd_lba+2),a
		push	hl
		call	sd_read
		pop	hl
		jr	nz,loadfail
		pop	af
		inc	a
		ld	de,512
		add	hl,de
		pop	bc
		djnz	loadblk
		ld	hl,bios_image		; the BIOS
		ld	de,bios
		ld	bc,bios_end - bios_image
		ldir
		ld	a,(sd_hc)
		ld	(bios_hc),a
		ld	a,(console)
		ld	(bios_con),a
		jp	bios

loadfail:	call	print
		db	"Read error. Press a key to try again"
		db	0dh, 0ah, 0
		ld	sp,ram
		call	getc
		jp	boot

; ---------------------------------------------------------------- the console

sioinit:	db	0, 18h			; reset
		db	4, 0c4h			; clock / 64, one stop bit, no parity
		db	1, 0			; no interrupts
		db	3, 0e1h			; receiver on, 8 bits
		db	5, 0eah			; transmitter on, 8 bits, DTR and RTS
sioinit_end:

console_ports:	ld	a,(console)
		add	a,SIOA_C
		ld	c,a
		ret

putc:		push	bc			; the character in C
		ld	b,c
		call	console_ports
putc1:		xor	a
		out	(c),a
		in	a,(c)
		and	4
		jr	z,putc1
		dec	c
		dec	c
		out	(c),b
		pop	bc
		ret

getc:		call	console_ports
getc1:		xor	a
		out	(c),a
		in	a,(c)
		rrca
		jr	nc,getc1
		dec	c
		dec	c
		in	a,(c)
		ret

print:		ex	(sp),hl			; the text after the call, up to a 0
print1:		ld	a,(hl)
		inc	hl
		or	a
		jr	z,print2
		ld	c,a
		call	putc
		jr	print1
print2:		ex	(sp),hl
		ret

both:		pop	hl			; the same, on both ports
both1:		ld	a,(hl)
		inc	hl
		or	a
		jr	z,both2
		ld	c,a
		xor	a
		ld	(console),a
		call	putc
		ld	a,1
		ld	(console),a
		call	putc
		jr	both1
both2:		jp	(hl)

		include	"sd.asm"

bios_image:
		incbin	"bios.bin"
bios_end:

; ---------------------------------------------------------------- variables, in RAM

sd_lba:		equ	ram
sd_hc:		equ	ram + 3
console:	equ	ram + 4
errnum:		equ	ram + 5
sd_slow:	equ	ram + 6
