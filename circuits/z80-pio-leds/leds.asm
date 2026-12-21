; Running light on port A of a Z80 PIO, with buttons that interrupt through port B.
; Assemble with: pasmo --hex leds.asm leds.hex
;
; Port 0: data A   port 1: data B   port 2: control A   port 3: control B
; PA0-PA7  LEDs to +5 V, so a 0 lights them
; PB0      button: changes the direction       PB1  button: next pattern
; PB7      LED behind a transistor, changes with every interrupt

dataa   equ 0
datab   equ 1
ctrla   equ 2
ctrlb   equ 3

        org 0
        ld sp,0                 ; the top of the memory
        jp start

        org 40h                 ; interrupt vectors
        defw button

patterns:
        defb 00000001b, 00000011b, 00010001b, 00001111b, 01010101b
npat    equ $-patterns

start:  im 2
        xor a
        ld i,a                  ; the vector table is in page 0
        ld a,0fh                ; port A: output with handshake
        out (ctrla),a
        ld a,button_vector
        out (ctrlb),a
        ld a,0cfh               ; port B: each bit for itself,
        out (ctrlb),a
        ld a,00000011b          ; bits 0 and 1 are inputs
        out (ctrlb),a
        ld a,10010111b          ; interrupt when one of them goes low
        out (ctrlb),a
        ld a,11111100b          ; only look at those two
        out (ctrlb),a
        ld d,0                  ; direction
        ld e,0                  ; number of the pattern
        ld h,0                  ; what port B shows
        xor a
        out (datab),a
        ei
        call load

next:   ld a,c
        cpl
        out (dataa),a
        call wait
        bit 0,d
        jr nz,right
        rlc c
        jr next
right:  rrc c
        jr next

wait:   push de
        ld de,STEPS             ; 26 clocks each
w1:     dec de
        ld a,d
        or e
        jr nz,w1
        pop de
        ret

load:   push hl                 ; pattern E goes to C
        ld hl,patterns
        ld a,e
        add a,l
        ld l,a
        ld c,(hl)
        pop hl
        ret

button: push af
        in a,(datab)
        bit 0,a
        jr nz,other
        ld a,d
        xor 1
        ld d,a
        jr done
other:  inc e
        ld a,e
        cp npat
        jr c,fits
        ld e,0
fits:   call load
done:   ld a,h
        xor 80h
        ld h,a
        out (datab),a
        pop af
        ei
        reti

button_vector equ 40h
STEPS   equ 12000               ; 78 ms at 4 MHz
        end
