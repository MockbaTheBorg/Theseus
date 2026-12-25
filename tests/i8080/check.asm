; A check of the 8080A and the 8085A, pin by pin, on a small computer with an 8251A USART at ports 00 (data)
; and 01 (control and status). It names the processor, counts ten ticks of an interrupt four times with HLT in
; between, printing a letter each time, and then gives back what it gets, in capitals. The 8085A also shows what
; RIM reads on SID, and raises SOD with SIM meanwhile. Assemble with pasmo, with I8085 set to 0 or 1.
;
; The 8080A takes RST 7 from the 8228; the 8085A takes RST 7.5. The source uses the Z80's names for the 8080's
; instructions, as pasmo knows them; RIM and SIM are given as bytes.
        org 0
        jp start
        org 38h                 ; RST 7
        jp tick
        org 3ch                 ; RST 7.5
        jp tick

start:  ld sp,0
        xor a                   ; three zeros and an internal reset: a known state, whatever came before
        out (1),a
        out (1),a
        out (1),a
        ld a,40h
        out (1),a
        ld a,4eh                ; mode: clock divided by 16, 8 data bits, no parity, 1 stop bit
        out (1),a
        ld a,37h                ; command: RTS and DTR low, errors cleared, receiver and transmitter on
        out (1),a
        ld hl,hello
        call print
        xor a
        ld (count),a
        ld a,'A'
        ld (letter),a
if I8085
        ld a,0cbh               ; SOD high; RST 7.5 unmasked; 6.5 and 5.5 masked
        db 30h                  ; SIM
endif
        ei
wait:   halt
        ld a,(count)
        cp 10
        jp c,wait
        xor a
        ld (count),a
        ld a,(letter)
        call put
        inc a
        ld (letter),a
        cp 'E'
        jp nz,wait
        di
if I8085
        db 20h                  ; RIM: SID in bit 7
        and 80h
        ld a,'0'
        jp z,sid
        inc a
sid:    call put
        ld a,40h                ; SOD low
        db 30h
endif
        ld hl,crlf
        call print

echo:   call get
        cp 'a'
        jp c,send
        cp 'z'+1
        jp nc,send
        and 0dfh
send:   call put
        cp 13
        jp nz,echo
        ld a,10
        call put
        jp echo

tick:   push af
        ld a,(count)
        inc a
        ld (count),a
        pop af
        ei
        ret

print:  ld a,(hl)
        or a
        ret z
        call put
        inc hl
        jp print

get:    in a,(1)
        and 2
        jp z,get
        in a,(0)
        ret

put:    push af
busy:   in a,(1)
        and 1
        jp z,busy
        pop af
        out (0),a
        ret

if I8085
hello:  db "8085A ready",13,10,0
else
hello:  db "8080A ready",13,10,0
endif
crlf:   db 13,10,0

count   equ 8000h
letter  equ 8001h
