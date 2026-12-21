; Seven lamps on a 82C55, kept moving by the interrupts of a Z80 CTC.
; Assemble with: pasmo --hex lamps.asm lamps.hex
;
; Ports 00-03: CTC, channel = A1 A0     ports 40-43: 82C55, A B C control
; PA0-PA6      lamps behind a ULN2003: a 1 lights them

ctc     equ 00h
porta   equ 40h
control equ 43h

        org 0
        ld sp,0                 ; the top of the memory
        im 2
        ld a,vectors / 256
        ld i,a
        ld a,80h                ; mode 0, everything is an output
        out (control),a
        xor a
        out (ctc),a             ; the low byte of the vectors
        ld a,0a5h               ; timer with interrupts, clock / 256, a time constant follows
        out (ctc),a
        xor a
        out (ctc),a             ; 256: an interrupt every 65536 clocks, 61 per second at 4 MHz
        ld de,0008h             ; D = 0: to the left. E: interrupts until the next step
        ld c,1                  ; the lamp
wait:   ei
        halt
        jr wait

timer:  dec e
        jr nz,done
        ld e,8
        ld a,c
        out (porta),a
        bit 0,d
        jr nz,right
        rlca
        ld c,a
        bit 6,a                 ; the last lamp: turn around
        jr z,done
        inc d
        jr done
right:  rrca
        ld c,a
        bit 0,a
        jr z,done
        dec d
done:   ei
        reti

        org 100h
vectors: defw timer, timer, timer, timer
        end
