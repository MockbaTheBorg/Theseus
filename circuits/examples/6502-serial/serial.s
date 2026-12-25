; A W65C02S computer with a 6850 ACIA: it greets the terminal, then sends back what is typed, in capitals.
; Assemble with: ca65 --cpu 65C02 serial.s, then ld65 -C serial.cfg -o serial.bin serial.o
;
; $0000-$7FFF  62256 RAM
; $8000-$BFFF  6850 ACIA: control and status at even addresses, data at odd ones
; $C000-$FFFF  27128 ROM, with this program
        .setcpu "65C02"

acia_ctl  = $8000
acia_data = $8001

        .code
reset:  ldx #$ff
        txs
        lda #$03                ; master reset of the ACIA
        sta acia_ctl
        lda #$15                ; clock divided by 16: 115200 baud from 1.8432 MHz; 8 bits, 1 stop bit
        sta acia_ctl
        ldx #0
:       lda hello,x
        beq echo
        jsr put
        inx
        bra :-

echo:   jsr get
        cmp #'a'
        bcc :+
        cmp #'z'+1
        bcs :+
        and #$df                ; a small letter becomes a capital
:       jsr put
        cmp #13
        bne echo
        lda #10                 ; a new line after each return
        jsr put
        bra echo

; Waits for a character and returns it in A.
get:    lda acia_ctl
        lsr a                   ; bit 0: a character came
        bcc get
        lda acia_data
        rts

; Sends A, when the transmitter is free.
put:    pha
:       lda acia_ctl
        and #$02                ; bit 1: the transmitter is empty
        beq :-
        pla
        sta acia_data
        rts

hello:  .byte "W65C02S ready", 13, 10, 0

irq:
nmi:    rti

        .segment "VECTORS"
        .word nmi, reset, irq
