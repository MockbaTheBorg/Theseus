; Checks the results and flags of each group of W65C02S instructions against the WDC datasheet, and prints
; "checks N failed M" and "done" through a 6850 ACIA at $8000. Each failed check prints its number first.
; SPDX-License-Identifier: AGPL-3.0-or-later
;
; Memory: RAM at $0000-$7FFF, the ACIA at $8000-$BFFF, the ROM at $C000-$FFFF. Build with ca65 and ld65 -C check.cfg.
        .setcpu "65C02"

acia_ctl  = $8000
acia_data = $8001

N = $80
V = $40
B = $10
D = $08
I = $04
Z = $02
C = $01

; A and the flags of the instruction before, against a value, and the flags in `mask`. Changes X and Y.
.macro expect value, flags, mask
        jsr check
        .byte value, flags, mask
.endmacro

        .zeropage
ptr:    .res 2
num:    .res 1          ; checks done
bad:    .res 1          ; checks failed
got:    .res 1
gotp:   .res 1
zp1:    .res 2
zp2:    .res 2
zp3:    .res 2
ticks:  .res 1          ; interrupts of the ACIA
brkp:   .res 1          ; P as BRK pushed it
brkd:   .res 1          ; P inside the handler
brka:   .res 2          ; the address BRK pushed

        .code
reset:  ldx #$ff
        txs
        cld
        stz num
        stz bad
        stz ticks
        lda #$03                ; master reset
        sta acia_ctl
        lda #$15                ; divide by 16, 8 bits and 1 stop bit, no interrupts
        sta acia_ctl

; ---- loads, stores and the addressing modes
        lda #$34
        sta $0234
        stz $0230
        lda #$00
        lda $0234
        expect $34, 0, N|Z
        ldx #$04
        lda $0230,x
        expect $34, 0, N|Z
        ldy #$f4
        lda $0140,y             ; crosses into the next page
        expect $34, 0, N|Z
        lda #<$0230
        sta zp1
        lda #>$0230
        sta zp1+1
        ldy #$04
        lda (zp1),y
        expect $34, 0, N|Z
        lda #$34
        sta zp2
        lda #$00
        lda (zp1)               ; the (zp) mode of the 65C02
        expect $00, Z, N|Z      ; $0230 holds 0
        lda #<$0234
        sta zp2
        lda #>$0234
        sta zp2+1
        ldx #zp2-zp1
        lda (zp1,x)
        expect $34, 0, N|Z
        lda #$80
        ldx #$03
        sta zp1+1,x             ; zp,X
        lda #$00
        lda zp3
        expect $80, N, N|Z
        stz $0234
        lda $0234
        expect $00, Z, N|Z
        lda #$55
        sta $0235
        ldx #$01
        stz $0234,x
        lda $0235
        expect $00, Z, N|Z

; ---- ADC and SBC in binary
        clc
        lda #$50
        adc #$50
        expect $a0, N|V, N|V|Z|C
        clc
        lda #$ff
        adc #$01
        expect $00, Z|C, N|V|Z|C
        sec
        lda #$50
        sbc #$f0
        expect $60, 0, N|V|Z|C
        sec
        lda #$50
        sbc #$b0
        expect $a0, N|V, N|V|Z|C
        sec
        lda #$40
        sbc #$40
        expect $00, Z|C, N|V|Z|C

; ---- ADC and SBC in decimal: N and Z follow the result on the 65C02
        sed
        sec
        lda #$58
        adc #$46
        expect $05, C, N|Z|C
        clc
        lda #$12
        adc #$34
        expect $46, 0, N|Z|C
        clc
        lda #$99
        adc #$01
        expect $00, Z|C, N|Z|C
        sec
        lda #$46
        sbc #$12
        expect $34, C, N|Z|C
        sec
        lda #$12
        sbc #$21
        expect $91, N, N|Z|C
        sec
        lda #$20
        sbc #$0f
        expect $0b, C, N|Z|C
        cld

; ---- compares
        lda #$40
        cmp #$40
        expect $40, Z|C, N|Z|C
        cmp #$41
        expect $40, N, N|Z|C
        ldx #$41
        cpx #$40
        txa
        expect $41, C, N|Z|C

; ---- logic and BIT
        lda #$f0
        and #$3c
        expect $30, 0, N|Z
        ora #$81
        expect $b1, N, N|Z
        eor #$b1
        expect $00, Z, N|Z
        lda #$c0
        sta zp1
        lda #$01
        bit zp1                 ; N and V from memory, Z from A and memory
        expect $01, N|V|Z, N|V|Z
        bit zp1
        bit #$01                ; Z alone
        expect $01, N|V, N|V|Z

; ---- shifts, rotations, increments
        lda #$81
        sec
        rol a
        expect $03, C, N|Z|C
        lsr a
        expect $01, C, N|Z|C
        clc
        ror a
        expect $00, Z|C, N|Z|C
        lda #$80
        sta zp1
        asl zp1
        lda zp1
        expect $00, Z, N|Z
        lda #$ff
        inc a
        expect $00, Z, N|Z
        dec a
        expect $ff, N, N|Z
        lda #$7f
        sta $0300
        ldx #$00
        inc $0300,x
        lda $0300
        expect $80, N, N|Z

; ---- TSB, TRB and the bit instructions
        lda #$0f
        sta zp1
        lda #$f0
        tsb zp1
        expect $f0, Z, Z
        lda zp1
        expect $ff, N, N|Z
        lda #$0f
        trb zp1
        expect $0f, 0, Z
        lda zp1
        expect $f0, N, N|Z
        stz zp1
        smb3 zp1
        lda zp1
        expect $08, 0, N|Z
        ldx #$00
        bbs3 zp1, :+
        ldx #$01
:       txa
        expect $00, Z, N|Z
        rmb3 zp1
        lda zp1
        expect $00, Z, N|Z
        ldx #$00
        bbr3 zp1, :+
        ldx #$01
:       txa
        expect $00, Z, N|Z
        ldx #$00
        bbs3 zp1, :+
        ldx #$01
:       txa
        expect $01, 0, N|Z

; ---- the stack
        lda #$12
        ldx #$34
        ldy #$56
        phx
        phy
        pha
        lda #$00
        plx
        ply
        pla
        stx zp1
        sty zp1+1
        expect $34, 0, N|Z
        lda zp1+1
        expect $56, 0, N|Z
        lda zp1
        expect $12, 0, N|Z
        sec
        sed
        php
        clc
        cld
        pla
        and #D|C
        expect D|C, 0, 0
        jsr sub
        expect $77, 0, N|Z

; ---- jumps: JMP (a,X), and JMP (a) across a page
        ldx #$02
        jmp (table,x)
        jmp fail
table:  .word fail, there
there:  lda #<there2
        sta $02ff
        lda #>there2
        sta $0300
        stz $0200
        jmp ($02ff)
fail:   lda #$ee
        bra :+
there2: lda #$00
:       expect $00, Z, N|Z

; ---- BRK: it pushes the address after its signature byte and P with B, then clears D
        sed
        brk
        .byte $ea
after:  cld
        lda brka
        expect <after, 0, 0
        lda brka+1
        expect >after, 0, 0
        lda brkp
        and #B|D
        expect B|D, 0, 0
        lda brkd
        and #D|I
        expect I, 0, 0

; ---- an interrupt request ends WAI; with I set, WAI goes on without the handler
        sei
        lda #$35                ; the transmitter asks for an interrupt while it is empty
        sta acia_ctl
        cli
        wai                     ; CLI lets one instruction run before the interrupt
        lda ticks
        expect $01, 0, N|Z
        sei
        lda #$35
        sta acia_ctl
        wai
        lda #$15
        sta acia_ctl
        cli
        lda ticks
        expect $01, 0, N|Z

; ---- the results
        ldx #0
:       lda text,x
        beq :+
        jsr put
        inx
        bra :-
:       lda num
        jsr hex
        ldx #0
:       lda text2,x
        beq :+
        jsr put
        inx
        bra :-
:       lda bad
        jsr hex
        ldx #0
:       lda text3,x
        beq :+
        jsr put
        inx
        bra :-
:       stp

text:   .byte "checks ", 0
text2:  .byte " failed ", 0
text3:  .byte 13, 10, "done", 13, 10, 0

sub:    lda #$77
        rts

; Compares A and the flags with the three bytes after the JSR, and returns after them with both unchanged.
check:  php
        cld
        sta got
        pla
        sta gotp
        pla
        sta ptr
        pla
        sta ptr+1
        inc num
        ldy #1
        lda got
        cmp (ptr),y
        bne @bad
        ldy #3
        lda gotp
        and (ptr),y
        dey
        cmp (ptr),y
        beq @good
@bad:   inc bad
        lda num
        jsr hex
        lda #' '
        jsr put
@good:  clc
        lda ptr
        adc #3
        tax
        lda ptr+1
        adc #0
        pha
        phx
        lda gotp
        pha
        lda got
        plp                     ; the flags as they came, D included
        rts

; A as two hexadecimal digits.
hex:    pha
        lsr a
        lsr a
        lsr a
        lsr a
        jsr digit
        pla
        and #$0f
digit:  cmp #10
        bcc :+
        adc #'a'-'0'-10-1
:       adc #'0'
put:    pha
:       lda acia_ctl
        and #$02                ; the transmit register is empty
        beq :-
        pla
        sta acia_data
        rts

irq:    pha
        phx
        tsx
        lda $0103,x             ; P as it was pushed
        and #B
        bne @brk
        lda #$15                ; no more interrupts from the transmitter
        sta acia_ctl
        inc ticks
        plx
        pla
        rti
@brk:   lda $0103,x
        sta brkp
        lda $0104,x
        sta brka
        lda $0105,x
        sta brka+1
        php
        pla
        sta brkd
        plx
        pla
        rti

nmi:    rti

        .segment "VECTORS"
        .word nmi, reset, irq
