; CompactFlash card in True IDE mode, 8 bits wide, for the 8080 and the 8085. SPDX-License-Identifier: AGPL-3.0-or-later
;
; The card's registers are at ports 10h to 17h. A block is 512 bytes, found by its number (LBA).
; The includer defines cf_lba (3 bytes, the block number).

CF_DATA:	equ	10h
CF_FEATURES:	equ	11h			; written; the error register when read
CF_COUNT:	equ	12h
CF_LBA0:	equ	13h
CF_LBA1:	equ	14h
CF_LBA2:	equ	15h
CF_LBA3:	equ	16h
CF_COMMAND:	equ	17h			; written; the status when read

; Waits until the card is not busy.
cf_wait:	in	a,(CF_COMMAND)
		and	80h
		jp	nz,cf_wait
		ret

; 8-bit transfers.
cf_init:	call	cf_wait
		ld	a,1
		out	(CF_FEATURES),a
		ld	a,0efh			; set features
		out	(CF_COMMAND),a
		jp	cf_wait

; One block at cf_lba, and the command in A.
cf_command:	push	af
		call	cf_wait
		ld	a,1
		out	(CF_COUNT),a
		ld	a,(cf_lba)
		out	(CF_LBA0),a
		ld	a,(cf_lba+1)
		out	(CF_LBA1),a
		ld	a,(cf_lba+2)
		out	(CF_LBA2),a
		ld	a,0e0h			; LBA, master
		out	(CF_LBA3),a
		pop	af
		out	(CF_COMMAND),a
		call	cf_wait
		in	a,(CF_COMMAND)
		and	9			; DRQ, and no error
		cp	8
		ret

; Reads the block at cf_lba to HL. Z when it worked.
cf_read:	push	bc
		push	hl
		ld	a,20h
		call	cf_command
		jp	nz,cf_done
		ld	b,0			; 256 times two bytes
cf_read1:	in	a,(CF_DATA)
		ld	(hl),a
		inc	hl
		in	a,(CF_DATA)
		ld	(hl),a
		inc	hl
		dec	b
		jp	nz,cf_read1
		xor	a
cf_done:	pop	hl
		pop	bc
		ret

; Writes HL to the block at cf_lba. Z when it worked.
cf_write:	push	bc
		push	hl
		ld	a,30h
		call	cf_command
		jp	nz,cf_done
		ld	b,0
cf_write1:	ld	a,(hl)
		out	(CF_DATA),a
		inc	hl
		ld	a,(hl)
		out	(CF_DATA),a
		inc	hl
		dec	b
		jp	nz,cf_write1
		call	cf_wait
		in	a,(CF_COMMAND)
		and	1			; error
		jp	cf_done
