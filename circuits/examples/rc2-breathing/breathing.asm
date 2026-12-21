; Five LEDs at the outputs of the counter array (PCA) of an AT89C51RC2 breathe one after the other. Each module
; makes 8-bit PWM; timer 0 changes the duties every 10 ms.
; Assemble with: sdas8051 -plosgff breathing.asm && sdld -i breathing
        .module breathing
        .area   CODE (ABS,CODE)

CCON    = 0xD8
CMOD    = 0xD9
CR      = 0xDE          ; CCON.6, the counter runs
PHASE   = 0x30

        .org    0x0000
start:  mov     sp, #0x40
        mov     CMOD, #0x02     ; count a quarter of the clock: PWM at 10.8 kHz
        mov     0xDA, #0x42     ; CCAPM0 to CCAPM4: ECOM and PWM
        mov     0xDB, #0x42
        mov     0xDC, #0x42
        mov     0xDD, #0x42
        mov     0xDE, #0x42
        setb    CR
        mov     tmod, #0x01     ; timer 0 with 16 bits
        mov     PHASE, #0
loop:   mov     a, PHASE
        acall   level
        mov     0xFA, a         ; CCAP0H
        mov     a, PHASE
        add     a, #51
        acall   level
        mov     0xFB, a
        mov     a, PHASE
        add     a, #102
        acall   level
        mov     0xFC, a
        mov     a, PHASE
        add     a, #153
        acall   level
        mov     0xFD, a
        mov     a, PHASE
        add     a, #204
        acall   level
        mov     0xFE, a
        inc     PHASE
        inc     PHASE
        mov     th0, #0xD8      ; 10000 cycles: 10.85 ms at 11.0592 MHz
        mov     tl0, #0xF0
        clr     tf0
        setb    tr0
wait:   jnb     tf0, wait
        clr     tr0
        sjmp    loop

; A triangle of the phase in A, squared so the eye sees even steps. The LEDs light while the pins are low, which
; is the case while the counter is below CCAPnL.
level:  jnb     acc.7, up
        cpl     a
up:     rl      a
        mov     b, a
        mul     ab
        mov     a, b
        ret
