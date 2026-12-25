| A check of the MC68000 on the 68000 computer of the examples, with its MC68681 at 400001. Each check runs a few
| instructions and compares D0 and the condition codes with what the Motorola manual gives; then the exceptions,
| STOP and a vectored interrupt from the DUART's timer. It prints the number of checks and of failures in
| hexadecimal, and the number of each check that failed. Assemble with GNU as for the 68000 and link at 0.

        .set    DUART, 0x400001         | registers at the odd addresses: register n at DUART + 2n
        .set    SRA, DUART + 2
        .set    TBA, DUART + 6
        .set    RAM, 0x208000           | scratch memory for the checks

        .text
        .long   0x210000, start         | the stack at the top of the RAM
        .long   unexpected, address_error, illegal, zero_divide, chk, trapv, privilege
        .long   unexpected, line_a, unexpected
        .rept   20
        .long   unexpected
        .endr
        .long   to_supervisor           | 32: TRAP #0
        .rept   4
        .long   unexpected
        .endr
        .long   trap5                   | 37: TRAP #5
        .rept   26
        .long   unexpected
        .endr
        .long   timer                   | 64: the DUART's own vector

| Begins a check: no interrupts, the condition codes as given.
        .macro  begin ccr=0
        move.w  #0x2700 + \ccr, %sr
        .endm

| Ends a check: the condition codes now go to D7; then D0 and D7 are compared with what they should be, and only
| the condition codes in mask count.
        .macro  result
        move.w  %sr, %d7
        .endm
        .macro  expect value, flags, mask=0x1f
        move.l  #\value, %d6
        move.w  #\flags, %d5
        move.w  #\mask, %d4
        bsr     verify
        .endm

start:  lea     DUART, %a5
        move.b  #0x10, 4(%a5)           | CRA: MR1A next
        move.b  #0x13, 0(%a5)           | MR1A: 8 bits, no parity
        move.b  #0x07, 0(%a5)           | MR2A: one stop bit
        move.b  #0x70, 8(%a5)           | ACR: set 1; the timer counts X1/16
        move.b  #0xcc, 2(%a5)           | CSRA: 38400 baud
        move.b  #0x05, 4(%a5)           | CRA: the receiver and the transmitter on
        clr.l   checks
        clr.l   failures
        lea     hello, %a0
        bsr     print

| ---- moves and arithmetic
        begin
        moveq   #-1, %d0
        result
        expect  0xffffffff, 0x08

        begin
        move.l  #0x7fffffff, %d0
        addq.l  #1, %d0
        result
        expect  0x80000000, 0x0a

        begin
        move.l  #0x123456ff, %d0
        add.b   #1, %d0
        result
        expect  0x12345600, 0x15

        begin
        moveq   #0, %d0
        sub.w   #1, %d0
        result
        expect  0x0000ffff, 0x19

        begin
        moveq   #3, %d0
        cmp.l   #5, %d0
        result
        expect  3, 0x09

        begin
        moveq   #1, %d0
        neg.l   %d0
        result
        expect  0xffffffff, 0x19

        begin   0x14                    | X and Z: the Z of ADDX goes only from 1 to 0
        moveq   #0, %d0
        moveq   #0, %d1
        addx.l  %d1, %d0
        result
        expect  1, 0x00

        begin   0x10
        moveq   #5, %d0
        moveq   #2, %d1
        subx.l  %d1, %d0
        result
        expect  2, 0x00

        begin
        move.l  #0x0000fffd, %d0
        moveq   #7, %d1
        muls.w  %d1, %d0
        result
        expect  0xffffffeb, 0x08

        begin
        move.l  #0xffff, %d0
        mulu.w  %d0, %d0
        result
        expect  0xfffe0001, 0x08

        begin
        move.l  #100001, %d0
        divu.w  #10, %d0
        result
        expect  0x00012710, 0x00

        begin
        moveq   #-7, %d0
        divs.w  #2, %d0
        result
        expect  0xfffffffd, 0x08

        begin                           | the quotient does not fit: D0 stays, V is set
        move.l  #0x10000, %d0
        divu.w  #1, %d0
        result
        expect  0x10000, 0x02, 0x03

| ---- decimal
        begin
        moveq   #0x19, %d0
        moveq   #0x28, %d1
        abcd    %d1, %d0
        result
        expect  0x47, 0x00, 0x15

        begin   0x04
        moveq   #0x10, %d0
        moveq   #0x01, %d1
        sbcd    %d1, %d0
        result
        expect  0x09, 0x00, 0x15

        begin   0x04
        moveq   #0x01, %d0
        nbcd    %d0
        result
        expect  0x99, 0x11, 0x15

| ---- shifts and rotations
        begin
        move.l  #0x12345678, %d0
        lsl.l   #4, %d0
        result
        expect  0x23456780, 0x11

        begin
        move.l  #0x8001, %d0
        asr.w   #1, %d0
        result
        expect  0x0000c000, 0x19

        begin
        moveq   #1, %d0
        ror.b   #1, %d0
        result
        expect  0x80, 0x09

        begin   0x10
        moveq   #0, %d0
        roxl.l  #1, %d0
        result
        expect  1, 0x00

        begin
        moveq   #0x40, %d0
        asl.b   #1, %d0
        result
        expect  0x80, 0x0a

        begin
        move.l  #0x12345678, %d0
        moveq   #40, %d1                | counts are modulo 64: 40 shifts clear a long
        lsr.l   %d1, %d0
        result
        expect  0, 0x04

| ---- bits and logic
        begin
        move.l  #0x12345678, %d0
        swap    %d0
        result
        expect  0x56781234, 0x00

        begin
        move.l  #0xff80, %d0
        ext.l   %d0
        result
        expect  0xffffff80, 0x08

        begin
        moveq   #0, %d0
        bchg    #31, %d0
        result
        expect  0x80000000, 0x04

        begin
        move.l  #0x0f0f, %d0
        not.w   %d0
        result
        expect  0x0000f0f0, 0x08

        begin   0x04
        moveq   #0, %d0
        seq     %d0
        result
        expect  0xff, 0x04

| ---- memory
        begin
        moveq   #1, %d0
        moveq   #2, %d1
        moveq   #3, %d2
        moveq   #4, %d3
        movem.l %d0-%d3, -(%sp)
        movem.l (%sp)+, %a1-%a4
        move.l  %a4, %d0
        add.l   %a1, %d0
        result
        expect  5, 0x00

        begin
        lea     RAM, %a0
        move.l  #0x11223344, %d0
        movep.l %d0, 0(%a0)
        moveq   #0, %d0
        movep.w 2(%a0), %d0             | the condition codes stay as MOVEQ left them
        result
        expect  0x2233, 0x04

        begin
        lea     RAM, %a0
        clr.b   (%a0)
        tas     (%a0)
        move.w  %sr, %d7
        moveq   #0, %d0
        move.b  (%a0), %d0
        expect  0x80, 0x04

        begin
        lea     RAM, %a0
        lea     RAM + 4, %a1
        move.l  #0x01020304, (%a0)
        move.l  #0x01020305, (%a1)
        cmpm.l  (%a0)+, (%a1)+
        move.w  %sr, %d7
        move.l  %a1, %d0
        sub.l   #RAM, %d0
        expect  8, 0x00

        begin
        move.l  %sp, %d0
        link    %a6, #-8
        sub.l   %sp, %d0
        unlk    %a6
        result
        expect  12, 0x00

        begin
        moveq   #0, %d0
        moveq   #4, %d1
1:      addq.l  #1, %d0
        dbra    %d1, 1b
        result
        expect  5, 0x00

        begin
        lea     RAM, %a0
        move.l  %a0, %usp
        move.l  %usp, %a1
        move.l  %a1, %d0
        result
        expect  RAM, 0x00

        begin
        bsr     seven
        result
        expect  0x77, 0x00

| ---- exceptions: each handler leaves the number of its vector in D0
        begin
        moveq   #0, %d0
        trap    #5
        result
        expect  37, 0x04

        begin
        moveq   #11, %d0
        chk.w   #10, %d0
        expect  6, 0, 0

        begin
        moveq   #1, %d0
        moveq   #0, %d1
        divu.w  %d1, %d0
        expect  5, 0, 0

        moveq   #0, %d0
        begin   0x02
        trapv
        expect  7, 0, 0

        begin
        moveq   #0, %d0
        illegal
        expect  4, 0, 0

        begin
        moveq   #0, %d0
        .word   0xa123                  | line A
        expect  10, 0, 0

        begin
        lea     RAM, %a0
        lea     after_odd, %a6
        move.w  1(%a0), %d1
after_odd:
        expect  RAM + 1, 0, 0           | the address that was reached

        begin
        moveq   #0, %d0
        andi.w  #0xdfff, %sr            | to user mode
        move.w  #0x2700, %sr            | privileged: vector 8
        trap    #0                      | back to supervisor mode
        expect  8, 0, 0

| ---- STOP, and the vectored interrupt of the DUART's timer, three times
        clr.l   ticks
        move.b  #64, 24(%a5)            | IVR
        move.b  #0, 12(%a5)             | CTUR
        move.b  #16, 14(%a5)            | CTLR: a period of 512 clocks of X1
        tst.b   28(%a5)                 | start the counter
        move.b  #0x08, 10(%a5)          | IMR: the counter/timer
        moveq   #2, %d1
1:      stop    #0x2000
        dbra    %d1, 1b
        move.w  #0x2700, %sr
        clr.b   10(%a5)
        move.l  ticks, %d0
        expect  3, 0, 0

| ---- the results
        lea     done1, %a0
        bsr     print
        move.l  checks, %d0
        bsr     hex
        lea     done2, %a0
        bsr     print
        move.l  failures, %d0
        bsr     hex
        lea     done3, %a0
        bsr     print
        stop    #0x2700

| Compares D0 with D6, and the condition codes in D7 with D5 under the mask in D4.
verify: addq.l  #1, checks
        cmp.l   %d6, %d0
        bne.s   1f
        and.w   %d4, %d7
        cmp.w   %d5, %d7
        bne.s   1f
        rts
1:      addq.l  #1, failures
        lea     failed, %a0
        bsr     print
        move.l  checks, %d0
        bsr     hex
        lea     crlf, %a0
        bra     print

seven:  moveq   #0x77, %d0
        rts

| The low byte of D0 in hexadecimal.
hex:    move.l  %d0, %d1
        lsr.b   #4, %d0
        bsr.s   digit
        move.l  %d1, %d0
digit:  and.b   #15, %d0
        add.b   #'0', %d0
        cmp.b   #'9', %d0
        bls.s   put
        addq.b  #7, %d0
put:    btst    #2, SRA
        beq.s   put
        move.b  %d0, TBA
        rts

print:  move.b  (%a0)+, %d0
        beq.s   1f
        bsr.s   put
        bra.s   print
1:      rts

| ---- handlers: each sets D0 to the number of its vector
zero_divide:
        moveq   #5, %d0
        rte

chk:    moveq   #6, %d0
        rte

trapv:  moveq   #7, %d0
        rte

trap5:  moveq   #37, %d0
        rte

illegal:                                | the stacked PC is that of the instruction
        moveq   #4, %d0
        addq.l  #2, 2(%sp)
        rte

line_a: moveq   #10, %d0
        addq.l  #2, 2(%sp)
        rte

address_error:                          | the long frame: the address reached, then go on at A6
        move.l  2(%sp), %d0
        lea     14(%sp), %sp
        jmp     (%a6)

privilege:
        moveq   #8, %d0
        addq.l  #4, 2(%sp)              | over the MOVE to SR
        rte

to_supervisor:
        or.w    #0x2000, (%sp)
        rte

timer:  addq.l  #1, ticks
        tst.b   DUART + 30              | stop counter: clears the interrupt; in timer mode it goes on
        rte

unexpected:
        lea     surprise, %a0
        bsr     print
        stop    #0x2700

hello:  .asciz  "68000 check\r\n"
done1:  .asciz  "checks "
done2:  .asciz  " failed "
done3:  .asciz  "\r\ndone\r\n"
failed: .asciz  "failed check "
surprise: .asciz "unexpected exception\r\n"
crlf:   .asciz  "\r\n"

        .bss
        .align  2
checks: .long   0
failures: .long 0
ticks:  .long   0
