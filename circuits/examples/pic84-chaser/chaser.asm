; A PIC16F84A moves a light back and forth over eight LEDs at port B. Timer 0 paces it; the button at RA4 makes
; it twice as fast while it is held.
; Assemble with: gpasm chaser.asm
        list    p=16f84a, r=dec
        include "p16f84a.inc"
        __config _XT_OSC & _WDT_OFF & _PWRTE_ON & _CP_OFF
        errorlevel -302, -1302

        cblock  0x0C
light
ticks
        endc

        org     0
        bsf     STATUS, RP0
        clrf    TRISB           ; port B drives the LEDs
        movlw   b'00000111'     ; timer 0 from the clock, 1:256: 65 ms for 256 counts at 4 MHz
        movwf   OPTION_REG
        bcf     STATUS, RP0
        movlw   1
        movwf   light
left:   call    show
        bcf     STATUS, C
        rlf     light, f
        btfss   light, 7
        goto    left
right:  call    show
        bcf     STATUS, C
        rrf     light, f
        btfss   light, 0
        goto    right
        goto    left

; Shows the light and waits for 128 counts of timer 0, half of that while the button is held.
show:   movf    light, w
        movwf   PORTB
        movlw   128
        btfss   PORTA, 4
        movlw   64
        movwf   ticks
        clrf    TMR0
wait:   movf    TMR0, w
        subwf   ticks, w
        btfsc   STATUS, C       ; TMR0 <= ticks
        goto    wait
        return

        end
