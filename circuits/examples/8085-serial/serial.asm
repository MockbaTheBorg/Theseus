; 8085A computer with a serial port of SID and SOD: it greets, then sends back what it gets, in capitals.
;
; The serial port is in software, at 9600 baud: 320 states of the 3.072 MHz clock for each bit. SIM writes SOD,
; RIM reads SID. The loops below count the 8085A's states; see the numbers in the comments.
;
; This source uses the Z80's names for the 8085A's instructions, as the pasmo assembler knows them, and only the
; instructions that the 8080 has. RIM and SIM, which only the 8085A has, are given as bytes.
rim     macro
        db 20h
        endm
sim     macro
        db 30h
        endm

        org 0
        ld sp,0                 ; the stack at the top of the RAM
        ld a,0c0h               ; SOD high: the line is idle
        sim
        ld hl,hello
print:  ld a,(hl)
        or a
        jp z,echo
        call put
        inc hl
        jp print

echo:   call get
        cp 'a'
        jp c,send
        cp 'z'+1
        jp nc,send
        and 0dfh                ; a capital
send:   call put
        cp 13
        jp nz,echo
        ld a,10                 ; a new line after a return
        call put
        jp echo

; Sends A: a start bit, eight data bits from the lowest, a stop bit. 320 states for each bit.
put:    push af
        push bc
        ld c,a
        ld b,10
        xor a                   ; carry clear: the start bit
pbit:   ld a,0                  ;  7
        rra                     ;  4  the carry to bit 7, SOD's
        or 40h                  ;  7  SOE: SIM writes SOD
        sim                     ;  4
        ld a,18                 ;  7
pwait:  dec a                   ;  4
        jp nz,pwait             ; 10, 7 at the end: 18 * 14 - 3 = 249
        nop                     ;  4
        nop                     ;  4
        scf                     ;  4  ones behind the data: the stop bit
        ld a,c                  ;  4
        rra                     ;  4  the next bit to the carry
        ld c,a                  ;  4
        dec b                   ;  4
        jp nz,pbit              ; 10  in all 320
        pop bc
        pop af
        ret

; Waits for a character and gives it in A. Each bit is read in its middle.
get:    push bc
gidle:  rim                     ;  4  SID in bit 7
        or a                    ;  4
        jp m,gidle              ; 10  the line is high while idle
        ld bc,800h              ; 10  eight bits, into C
        ld a,11                 ;  7
ghalf:  dec a                   ;  4
        jp nz,ghalf             ; 10, 7 at the end: 11 * 14 - 3 = 151
gbit:   ld a,20                 ;  7
gwait:  dec a                   ;  4
        jp nz,gwait             ; 10, 7 at the end: 20 * 14 - 3 = 277
        rim                     ;  4  the bit, about 160 states after the start of the first data bit
        rla                     ;  4  SID to the carry
        ld a,c                  ;  4
        rra                     ;  4  into bit 7 of C: the lowest bit comes first
        ld c,a                  ;  4
        dec b                   ;  4
        jp nz,gbit              ; 10  in all 318
        ld a,c
        pop bc
        ret

hello:  db "8085A ready",13,10,0
