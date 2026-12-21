; A PIC16F873 with a character LCD on four data lines: a text, a character of our own, and the time since the start.
; Assemble with: gpasm clock.asm
        list    p=16f873a
        include "p16f873a.inc"
        __config _HS_OSC & _WDT_OFF & _PWRTE_OFF & _BODEN_OFF & _LVP_OFF & _CP_OFF
        errorlevel -302, -1302, -305

#define RS      PORTB,1         ; D4 to D7 are RB4 to RB7, R/W is at ground
#define ENABLE  PORTB,2

        cblock  0x20
value
wait1
wait2
index
hundredths                      ; units of 10 ms
tenths
seconds
minutes
hours
        endc

        org     0
        clrf    PORTB
        banksel TRISB
        movlw   0x09
        movwf   TRISB
        banksel PORTB

        movlw   .20             ; the display needs 10 ms for itself
        call    pause
        movlw   0x30            ; three times: 8 bits, wherever it was before
        call    half
        movlw   .5
        call    pause
        movlw   0x30
        call    half
        movlw   .1
        call    pause
        movlw   0x30
        call    half
        movlw   .1
        call    pause
        movlw   0x20            ; 4 bits
        call    half
        movlw   .1
        call    pause
        movlw   0x28            ; two lines
        call    command
        movlw   0x0c            ; on, no cursor
        call    command
        movlw   0x06            ; from left to right
        call    command
        movlw   0x01            ; clear
        call    command

        movlw   0x48            ; character 1 is a ship
        call    command
        clrf    index
ship    movf    index,w
        call    picture
        call    character
        incf    index,f
        btfss   index,3
        goto    ship

        movlw   0x80
        call    command
        clrf    index
heading movf    index,w
        call    text
        andlw   0xff
        btfsc   STATUS,Z
        goto    ready
        call    character
        incf    index,f
        goto    heading

ready   clrf    hundredths
        clrf    tenths
        clrf    seconds
        clrf    minutes
        clrf    hours
        movlw   high .9999      ; Timer 1 starts again every 10000 cycles, which are 10 ms
        movwf   CCPR1H
        movlw   low .9999
        movwf   CCPR1L
        clrf    TMR1H
        clrf    TMR1L
        movlw   0x0b
        movwf   CCP1CON
        bsf     T1CON,TMR1ON

again   movlw   0xc2            ; the second line
        call    command
        movf    hours,w
        call    two
        movlw   ':'
        call    character
        movf    minutes,w
        call    two
        movlw   ':'
        call    character
        movf    seconds,w
        call    two
        movlw   '.'
        call    character
        movf    tenths,w
        addlw   '0'
        call    character

tick    btfss   PIR1,CCP1IF
        goto    tick
        bcf     PIR1,CCP1IF
        incf    hundredths,f
        movlw   .10
        subwf   hundredths,w
        btfss   STATUS,Z
        goto    tick
        clrf    hundredths
        incf    tenths,f
        movlw   .10
        subwf   tenths,w
        btfss   STATUS,Z
        goto    again
        clrf    tenths
        incf    seconds,f
        movlw   .60
        subwf   seconds,w
        btfss   STATUS,Z
        goto    again
        clrf    seconds
        incf    minutes,f
        movlw   .60
        subwf   minutes,w
        btfss   STATUS,Z
        goto    again
        clrf    minutes
        incf    hours,f
        goto    again

two     movwf   index           ; a number from 0 to 99
        movlw   '0'
        movwf   value
tens    movlw   .10
        subwf   index,w
        btfss   STATUS,C
        goto    ones
        movwf   index
        incf    value,f
        goto    tens
ones    movf    value,w
        call    character
        movf    index,w
        addlw   '0'

character
        bsf     RS
        goto    send
command bcf     RS
send    movwf   value
        call    half
        swapf   value,w
        call    half
        btfsc   RS
        goto    short
        movlw   .2              ; clearing takes 1.5 ms
        goto    pause
short   movlw   .12             ; 60 us
        movwf   wait2
        nop
        nop
        decfsz  wait2,f
        goto    $-3
        return

half    andlw   0xf0            ; puts the high half of W on D4 to D7
        movwf   wait1
        movlw   0x0f
        andwf   PORTB,w
        iorwf   wait1,w
        movwf   PORTB
        bsf     ENABLE
        bcf     ENABLE
        return

pause   movwf   wait1           ; W milliseconds
        movlw   .249
        movwf   wait2
        nop
        decfsz  wait2,f
        goto    $-2
        decfsz  wait1,f
        goto    $-6
        return

text    addwf   PCL,f
        dt      "  Theseus ", 1, 0
picture addwf   PCL,f
        dt      0x04, 0x06, 0x07, 0x04, 0x1f, 0x0e, 0x00, 0x00

        end
