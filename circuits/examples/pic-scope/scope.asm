; A small oscilloscope: a PIC16F873 measures AN0 and draws 128 samples on an LCD with KS0108.
; Assemble with: gpasm scope.asm
        list    p=16f873a
        include "p16f873a.inc"
        __config _HS_OSC & _WDT_OFF & _PWRTE_OFF & _BODEN_OFF & _LVP_OFF & _CP_OFF
        errorlevel -302, -1302, -305

#define DATA_   PORTC,0         ; the data lines are port B, R/W is at ground
#define ENABLE  PORTC,1
#define LEFT    PORTC,2         ; CS1 and CS2, low selects
#define RIGHT   PORTC,3
#define RESET_  PORTC,4

        cblock  0x20
count
wait1
strip
column
row
lowest
highest
before
cell
bits
        endc
FIRST   equ     0x30            ; 64 samples here and 64 in the next bank
SECOND  equ     0xb0

        org     0
        clrf    PORTB
        movlw   0x0c
        movwf   PORTC
        banksel TRISB
        clrf    TRISB
        movlw   0xe0
        movwf   TRISC
        movlw   0x4e            ; only AN0 is analog, the result stands left
        movwf   ADCON1
        banksel PORTB
        movlw   0x41            ; a clock of 2 us: 8 MHz / 16
        movwf   ADCON0
        call    rest
        bsf     RESET_
        call    rest
        bcf     LEFT            ; both halves
        bcf     RIGHT
        movlw   0x3f            ; on
        call    command
        movlw   0xc0            ; the first line is at the top
        call    command

; Waits for the signal to rise through the middle, but not forever.
frame   clrf    count
below   call    sample
        andlw   0x20
        btfss   STATUS,Z        ; the lower half of the screen has bit 5 set
        goto    above
        decfsz  count,f
        goto    below
above   clrf    count
rising  call    sample
        andlw   0x20
        btfsc   STATUS,Z
        goto    record
        decfsz  count,f
        goto    rising

record  movlw   FIRST
        movwf   FSR
        movlw   .128
        movwf   count
store   call    sample
        movwf   INDF
        incf    FSR,f
        movlw   FIRST+.64
        subwf   FSR,w
        movlw   SECOND
        btfsc   STATUS,Z
        movwf   FSR
        decfsz  count,f
        goto    store

; The screen: eight pages of eight rows, each in two halves of 64 columns.
        clrf    strip
pages   bcf     LEFT
        bcf     RIGHT
        movf    strip,w
        iorlw   0xb8
        call    command
        movlw   0x40
        call    command
        movlw   FIRST
        movwf   FSR
        movf    INDF,w
        movwf   before
        clrf    column
columns bcf     LEFT            ; which half
        bsf     RIGHT
        btfss   column,6
        goto    chosen
        bsf     LEFT
        bcf     RIGHT
chosen  movf    INDF,w          ; a line from the sample before to this one
        movwf   lowest
        movwf   highest
        movf    before,w
        subwf   lowest,w
        movf    before,w
        btfsc   STATUS,C
        movwf   lowest
        btfss   STATUS,C
        movwf   highest
        movf    INDF,w
        movwf   before
        bcf     STATUS,C
        rlf     strip,w
        movwf   row
        rlf     row,f
        rlf     row,f
        movlw   .8
        movwf   bits
dots    movf    lowest,w
        subwf   row,w
        btfss   STATUS,C
        goto    put
        movf    row,w
        subwf   highest,w
put     rrf     cell,f
        incf    row,f
        decfsz  bits,f
        goto    dots
        movf    strip,w          ; a dotted line in the middle
        xorlw   4
        btfss   STATUS,Z
        goto    write
        movlw   3
        andwf   column,w
        btfsc   STATUS,Z
        bsf     cell,0
write   movf    cell,w
        bsf     DATA_
        movwf   PORTB
        bsf     ENABLE
        nop
        bcf     ENABLE
        bcf     DATA_
        incf    FSR,f
        movlw   FIRST+.64
        subwf   FSR,w
        movlw   SECOND
        btfsc   STATUS,Z
        movwf   FSR
        incf    column,f
        btfss   column,7
        goto    columns
        incf    strip,f
        btfss   strip,3
        goto    pages
        goto    frame

command movwf   PORTB
        bsf     ENABLE
        nop
        bcf     ENABLE
rest    movlw   .10             ; 15 us
        movwf   wait1
        decfsz  wait1,f
        goto    $-1
        return

sample  call    rest            ; the capacitor of the converter needs time
        bsf     ADCON0,GO
        btfsc   ADCON0,GO
        goto    $-1
        rrf     ADRESH,w        ; 0 V is row 63, 5 V is row 0
        movwf   wait1
        rrf     wait1,w
        andlw   0x3f
        xorlw   0x3f
        return

        end
