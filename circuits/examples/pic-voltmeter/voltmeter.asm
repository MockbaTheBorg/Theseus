; A voltmeter from 0 to 5 V with a PIC16F873 and a display of four digits. It also sends each value at 9600 baud.
; Assemble with: gpasm voltmeter.asm
        list    p=16f873a
        include "p16f873a.inc"
        __config _HS_OSC & _WDT_OFF & _PWRTE_ON & _BODEN_OFF & _LVP_OFF & _CP_OFF
        errorlevel -302, -1302, -305

        cblock  0x20
digits:4                        ; segments of each digit
number:4                        ; the same as numbers
rest_low                        ; what is left of the measurement
rest_high
copy_low
copy_high
count
place
wait1
wait2
        endc
        cblock  0x70            ; saved_w also takes 0xf0, when an interrupt comes in bank 1
saved_w
saved_status
saved_fsr
digit
select
        endc

        org     0
        goto    start

        org     4               ; every 1.024 ms: the next digit
        movwf   saved_w
        swapf   STATUS,w
        clrf    STATUS          ; bank 0
        movwf   saved_status
        movf    FSR,w
        movwf   saved_fsr
        bcf     INTCON,TMR0IF
        movlw   0xf0            ; all digits off while the segments change
        andwf   PORTC,f
        movlw   digits
        addwf   digit,w
        movwf   FSR
        movf    INDF,w
        movwf   PORTB
        movf    select,w
        iorwf   PORTC,f
        bcf     STATUS,C
        rlf     select,f
        incf    digit,f
        btfss   digit,2
        goto    leave
        clrf    digit
        movlw   1
        movwf   select
leave   movf    saved_fsr,w
        movwf   FSR
        swapf   saved_status,w
        movwf   STATUS
        swapf   saved_w,f
        swapf   saved_w,w
        retfie

shape   addwf   PCL,f           ; segments a to g are RB0 to RB6, the point is RB7
        retlw   0x3f
        retlw   0x06
        retlw   0x5b
        retlw   0x4f
        retlw   0x66
        retlw   0x6d
        retlw   0x7d
        retlw   0x07
        retlw   0x7f
        retlw   0x6f

start   clrf    PORTB
        clrf    PORTC
        clrf    digits
        clrf    digits+1
        clrf    digits+2
        clrf    digits+3
        clrf    digit
        movlw   1
        movwf   select
        banksel TRISB
        clrf    TRISB
        movlw   0xf0
        movwf   TRISC
        movlw   0x81            ; Timer 0 counts cycles, divided by 4
        movwf   OPTION_REG
        movlw   0x8e            ; only AN0 is analog, the result stands right
        movwf   ADCON1
        movlw   .25
        movwf   SPBRG
        movlw   0x24
        movwf   TXSTA
        banksel PORTA
        movlw   0x90
        movwf   RCSTA
        movlw   0x41            ; a clock of 2 us, channel 0, on
        movwf   ADCON0
        movlw   0xa0
        movwf   INTCON

measure call    pause
        bsf     ADCON0,GO
        btfsc   ADCON0,GO
        goto    $-1
        movf    ADRESH,w
        movwf   rest_high
        banksel ADRESL
        movf    ADRESL,w
        banksel PORTA
        movwf   rest_low

; Volts are the measurement times 5 / 1024. What is left over gives the next digit, times 10.
        movf    rest_low,w
        movwf   copy_low
        movf    rest_high,w
        movwf   copy_high
        call    twice
        call    twice
        call    plus            ; 5 times
        movlw   number
        movwf   FSR
        movlw   4
        movwf   place
next    rrf     rest_high,w          ; the whole part: divided by 1024
        movwf   INDF
        rrf     INDF,f
        movlw   0x0f
        andwf   INDF,f
        incf    FSR,f
        movlw   3
        andwf   rest_high,f
        movf    rest_low,w
        movwf   copy_low
        movf    rest_high,w
        movwf   copy_high
        call    twice
        call    twice
        call    plus
        call    twice           ; 10 times
        decfsz  place,f
        goto    next

        movf    number,w
        call    shape
        iorlw   0x80
        movwf   digits
        movf    number+1,w
        call    shape
        movwf   digits+1
        movf    number+2,w
        call    shape
        movwf   digits+2
        movf    number+3,w
        call    shape
        movwf   digits+3

        movf    number,w
        call    send_digit
        movlw   '.'
        call    send
        movf    number+1,w
        call    send_digit
        movf    number+2,w
        call    send_digit
        movf    number+3,w
        call    send_digit
        movlw   ' '
        call    send
        movlw   'V'
        call    send
        movlw   .13
        call    send
        movlw   .10
        call    send
        goto    measure

twice   bcf     STATUS,C
        rlf     rest_low,f
        rlf     rest_high,f
        return

plus    movf    copy_low,w
        addwf   rest_low,f
        btfsc   STATUS,C
        incf    rest_high,f
        movf    copy_high,w
        addwf   rest_high,f
        return

send_digit
        addlw   '0'
send    btfss   PIR1,TXIF
        goto    send
        movwf   TXREG
        return

pause   movlw   .130            ; a tenth of a second
        movwf   wait1
        clrf    wait2
        decfsz  wait2,f
        goto    $-1
        decfsz  wait1,f
        goto    $-3
        return

        end
