; 8080A computer with a serial port: it greets, then sends back what it gets, in capitals.
;
; The 8251A USART is at ports 00 (data) and 01 (control and status): its chip select is A7 and C/D is A0. This
; source uses the Z80's names for the 8080's instructions, as the pasmo assembler knows them, and only the
; instructions that the 8080 has.
        org 0
        ld sp,0                 ; the stack at the top of the RAM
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

get:    in a,(1)                ; wait for RxRDY
        and 2
        jp z,get
        in a,(0)
        ret

put:    push af
busy:   in a,(1)                ; wait for TxRDY
        and 1
        jp z,busy
        pop af
        out (0),a
        ret

hello:  db "8080A ready",13,10,0
