| A check of the 68k nano board, without its ROM: the RAM, the TL16C550 in loopback with its FIFO, the card's
| status, and the interrupt of the UART, autovectored by VPA while DTACK is tied low. Each character typed comes
| back as the next one. Assemble with the GNU assembler for m68k, at address 0.
	.equ	UART, 0xA00000		| registers at the even addresses
	.equ	RBR, 0
	.equ	IER, 2
	.equ	IIR, 4
	.equ	FCR, 4
	.equ	LCR, 6
	.equ	MCR, 8
	.equ	LSR, 10
	.equ	CARD, 0x900000		| registers at the odd addresses
	.equ	RAM, 0xE00000

	.long	0xF00000, start		| the stack at the end of the RAM, and the reset
	.org	0x64
	.long	interrupt		| autovector 1
	.org	0x400
start:	lea	UART, %a1
	move.b	#0x07, FCR(%a1)		| FIFOs on and empty
	move.b	#0x83, LCR(%a1)		| 8 bits, no parity, 1 stop bit; the divisor latch
	move.b	#13, RBR(%a1)		| 12 MHz / 16 / 13: 57600 baud
	move.b	#0, IER(%a1)
	move.b	#0x03, LCR(%a1)
	lea	RAM, %a0		| a word in each RAM chip, and both
	move.l	#0x12345678, (%a0)
	move.b	#0xAB, 1(%a0)
	cmp.l	#0x12AB5678, (%a0)
	bne	fail
	clr.l	RAM+0x80000		| A19 tells the halves of the RAM apart
	cmp.l	#0x12AB5678, (%a0)
	bne	fail
| Loopback: three characters go round inside the chip and wait in the FIFO.
	move.b	#0x10, MCR(%a1)
	moveq	#'a', %d0
	bsr	send
	moveq	#'b', %d0
	bsr	send
	moveq	#'c', %d0
	bsr	send
	move.l	#20000, %d1
1:	btst	#6, LSR(%a1)		| the transmitter empty
	dbne	%d1, 1b
	lea	text, %a2
	moveq	#2, %d1
2:	btst	#0, LSR(%a1)
	beq	fail
	move.b	RBR(%a1), %d0
	cmp.b	(%a2)+, %d0
	bne	fail
	dbra	%d1, 2b
	btst	#0, LSR(%a1)		| the FIFO is empty again
	bne	fail
	move.b	#0, MCR(%a1)
	lea	hello, %a0
	bsr	puts
	move.b	CARD+15, %d0		| the card: ready and seeking done
	bsr	hex
	move.b	#0x01, IER(%a1)		| the receiver interrupts
	move.w	#0x2000, %sr
idle:	stop	#0x2000
	bra	idle

interrupt:
	move.b	IIR(%a1), %d1
1:	btst	#0, LSR(%a1)
	beq	2f
	move.b	RBR(%a1), %d0
	addq.b	#1, %d0
	bsr	putc
	bra	1b
2:	rte

fail:	lea	bad, %a0
	bsr	puts
	bra	.

send:	btst	#5, LSR(%a1)
	beq	send
	move.b	%d0, RBR(%a1)
	rts

puts:	move.b	(%a0)+, %d0
	beq	1f
	bsr	putc
	bra	puts
1:	rts

putc:	btst	#5, LSR(%a1)
	beq	putc
	move.b	%d0, RBR(%a1)
	rts

hex:	move.b	%d0, %d2
	lsr.b	#4, %d0
	bsr	1f
	move.b	%d2, %d0
1:	and.b	#15, %d0
	add.b	#'0', %d0
	cmp.b	#'9', %d0
	ble	putc
	addq.b	#7, %d0
	bra	putc

text:	.ascii	"abc"
hello:	.asciz	"nano check, card "
bad:	.asciz	"nano check failed"
