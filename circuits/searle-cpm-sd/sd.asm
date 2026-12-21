; SD card in SPI mode through the shift registers of the Searle CP/M computer with an SD card.
; SPDX-License-Identifier: AGPL-3.0-or-later
;
; Port 10h written: the byte goes into the 74LS165, which sends it on MOSI, most significant bit first.
; Port 18h written: one clock on SCK. The card takes MOSI at the rising edge, the 74HC595 takes MISO.
; Port 10h read: the eight bits that came back, from the 74HC595.
; Port 20h written: bit 0 is CS of the card, 0 selects it.
;
; The includer defines sd_hc (1 byte, nonzero for SDHC), sd_slow (1 byte) and sd_lba (3 bytes, the block number).

SPI_DATA:	equ	10h
SPI_CLOCK:	equ	18h
SPI_CS:		equ	20h

; A out, A in: eight clocks of 11 T-states, about 600 kHz at 7.3728 MHz, or about 120 kHz while sd_slow is
; set, as cards want below 400 kHz until they are ready.
spi:		out	(SPI_DATA),a
		ld	a,(sd_slow)
		or	a
		jr	nz,spi_slowly
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		in	a,(SPI_DATA)
		ret
spi_slowly:	push	bc
		ld	b,8
spi_slow1:	out	(SPI_CLOCK),a
		ex	(sp),hl
		ex	(sp),hl
		djnz	spi_slow1
		pop	bc
		in	a,(SPI_DATA)
		ret

spi_ff:		ld	a,0ffh
		jr	spi

sd_select:	xor	a
		out	(SPI_CS),a
		ret

sd_deselect:	ld	a,1
		out	(SPI_CS),a
		jr	spi_ff			; the card lets go of MISO after one more byte

; Command A with the argument in BCDE, B the highest byte. Returns R1 in A.
sd_command:	push	af
		call	spi_ff			; a gap before each command
		pop	af
		push	af
		or	40h
		call	spi
		ld	a,b
		call	spi
		ld	a,c
		call	spi
		ld	a,d
		call	spi
		ld	a,e
		call	spi
		pop	af
		ld	h,95h			; the CRC of CMD0
		or	a
		jr	z,sd_crc
		ld	h,87h			; of CMD8 with 1AAh
		cp	8
		jr	z,sd_crc
		ld	h,1
sd_crc:		ld	a,h
		call	spi
		ld	l,10			; R1 comes within 8 bytes
sd_r1:		call	spi_ff
		bit	7,a
		ret	z
		dec	l
		jr	nz,sd_r1
		ret

sd_noarg:	ld	bc,0
		ld	d,b
		ld	e,b
		jp	sd_command

; Wakes the card and puts it into SPI mode. Returns Z when it is ready, else NZ with an error number in A:
; 1 no answer to CMD0, 2 no answer to ACMD41, 3 CMD58 failed.
sd_init:	ld	a,1
		ld	(sd_slow),a
		out	(SPI_CS),a
		ld	b,10			; 80 clocks with CS high, slowly: below 400 kHz until the card is ready
sd_wake:	push	bc
		ld	a,0ffh
		out	(SPI_DATA),a
		ld	b,8
sd_wake1:	out	(SPI_CLOCK),a
		ex	(sp),hl
		ex	(sp),hl
		djnz	sd_wake1
		pop	bc
		djnz	sd_wake
		call	sd_select
		ld	b,20
sd_cmd0:	push	bc
		xor	a
		call	sd_noarg
		pop	bc
		cp	1
		jr	z,sd_idle
		djnz	sd_cmd0
		ld	a,1
		jp	sd_fail
sd_idle:	ld	bc,0
		ld	de,01aah
		ld	a,8
		call	sd_command
		ld	(sd_hc),a		; 1: a version 2 card that may be SDHC; 5: version 1
		cp	1
		jr	nz,sd_acmd
		call	spi_ff			; the rest of R7
		call	spi_ff
		call	spi_ff
		call	spi_ff
sd_acmd:	ld	hl,0			; tries, each after about 1 ms
sd_try:		push	hl
		ld	a,55
		call	sd_noarg
		ld	bc,4000h		; HCS: the host knows SDHC
		ld	a,(sd_hc)
		cp	1
		jr	z,sd_hcs
		ld	b,0
sd_hcs:		ld	de,0
		ld	a,41
		call	sd_command
		pop	hl
		or	a
		jr	z,sd_ready
		ld	b,0
sd_wait:	ex	(sp),hl
		ex	(sp),hl
		djnz	sd_wait
		inc	hl
		ld	a,h
		cp	8			; about two seconds
		jr	c,sd_try
		ld	a,2
		jp	sd_fail
sd_ready:	ld	a,(sd_hc)
		cp	1
		ld	a,0
		jr	nz,sd_kind		; a version 1 card counts in bytes
		ld	a,58
		call	sd_noarg
		or	a
		ld	a,3
		jr	nz,sd_fail
		call	spi_ff
		push	af
		call	spi_ff
		call	spi_ff
		call	spi_ff
		pop	af
		and	40h			; CCS
sd_kind:	ld	(sd_hc),a
		or	a
		jr	nz,sd_done
		ld	bc,0			; blocks of 512 bytes
		ld	de,512
		ld	a,16
		call	sd_command
sd_done:	call	sd_deselect
		xor	a
		ld	(sd_slow),a
		ret
sd_fail:	push	af
		call	sd_deselect
		xor	a
		ld	(sd_slow),a
		pop	af
		or	a
		ret

; Command A for the block sd_lba: SDHC cards take the number, others the byte address.
sd_block:	push	af
		ld	de,(sd_lba)
		ld	a,(sd_lba+2)
		ld	c,a
		ld	b,0
		ld	a,(sd_hc)
		or	a
		jr	nz,sd_address
		ld	b,c			; times 512: shift by 8, then by 1
		ld	c,d
		ld	d,e
		ld	e,0
		sla	d
		rl	c
		rl	b
sd_address:	call	sd_select
		pop	af
		jp	sd_command

; Reads block sd_lba into (HL). Returns Z when it went well.
sd_read:	push	hl
		ld	a,17
		call	sd_block
		pop	hl
		or	a
		jr	nz,sd_error
		ld	bc,0			; the card may take a while to find it
sd_token:	call	spi_ff
		cp	0feh
		jr	z,sd_data
		dec	bc
		ld	a,b
		or	c
		jr	nz,sd_token
		jr	sd_error
sd_data:	ld	d,2
		ld	c,SPI_DATA		; for INI
sd_half:	ld	b,0
sd_byte:	ld	a,0ffh
		out	(SPI_DATA),a
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		out	(SPI_CLOCK),a
		ini				; B counts down
		jr	nz,sd_byte
		dec	d
		jr	nz,sd_half
		call	spi_ff			; CRC
		call	spi_ff
		call	sd_deselect
		xor	a
		ret
sd_error:	call	sd_deselect
		or	1
		ret

; Writes (HL) to block sd_lba. Returns Z when the card took it.
sd_write:	push	hl
		ld	a,24
		call	sd_block
		pop	hl
		or	a
		jr	nz,sd_error
		call	spi_ff
		ld	a,0feh
		call	spi
		ld	c,2
sd_whalf:	ld	b,0
sd_wbyte:	ld	a,(hl)
		inc	hl
		call	spi
		djnz	sd_wbyte
		dec	c
		jr	nz,sd_whalf
		call	spi_ff			; CRC, not checked
		call	spi_ff
		call	spi_ff
		and	1fh
		cp	5
		jr	nz,sd_error
		ld	bc,0
sd_busy:	call	spi_ff
		or	a
		jr	nz,sd_stored
		dec	bc			; about 1.3 s at most
		ld	a,b
		or	c
		jr	nz,sd_busy
		jr	sd_error
sd_stored:	call	sd_deselect
		xor	a
		ret
