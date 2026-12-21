; A PIC16F873 with two displays on one I2C bus: a character LCD behind a PCF8574 backpack at 27h, and an OLED of
; 128 x 32 dots with an SSD1306 at 3Ch. The OLED shows a wave that moves; the LCD counts the pictures.
; Assemble with: gpasm i2c.asm
        list    p=16f873a, r=dec
        include "p16f873a.inc"
        __config _XT_OSC & _WDT_OFF & _PWRTE_ON & _BODEN_OFF & _LVP_OFF & _CP_OFF
        errorlevel -302, -1302, -305

LCD     equ     0x27 << 1
OLED    equ     0x3c << 1
LIGHT   equ     0x08            ; P3 of the backpack: the backlight
ENABLE  equ     0x04            ; P2: E

        cblock  0x20
value
flags                           ; bit 0: RS
wait1
wait2
column
slice
phase
dot
count:4                         ; the pictures, in decimal: thousands first
index
        endc

        org     0
        goto    main

; ---- tables, all within the first 256 words, as ADDWF PCL needs

text
        addwf   PCL,f
        dt      "I2C: LCD + OLED"
        retlw   0

oled_setup
        addwf   PCL,f
        dt      0xae, 0xd5, 0x80, 0xa8, 0x1f, 0xd3, 0x00, 0x40, 0x8d, 0x14, 0x20, 0x00, 0xa1, 0xc8
        dt      0xda, 0x02, 0x81, 0x8f, 0xd9, 0xf1, 0xdb, 0x40, 0xa4, 0xa6, 0x2e, 0xaf
        dt      0x21, 0, 127, 0x22, 0, 3
oled_setup_end

wave                            ; row of the wave, 0 to 31, for W from 0 to 63
        addwf   PCL,f
        retlw   16
        retlw   17
        retlw   19
        retlw   20
        retlw   21
        retlw   23
        retlw   24
        retlw   25
        retlw   26
        retlw   27
        retlw   28
        retlw   29
        retlw   30
        retlw   30
        retlw   31
        retlw   31
        retlw   31
        retlw   31
        retlw   31
        retlw   30
        retlw   30
        retlw   29
        retlw   28
        retlw   27
        retlw   26
        retlw   25
        retlw   24
        retlw   23
        retlw   21
        retlw   20
        retlw   19
        retlw   17
        retlw   16
        retlw   14
        retlw   12
        retlw   11
        retlw   10
        retlw   8
        retlw   7
        retlw   6
        retlw   5
        retlw   4
        retlw   3
        retlw   2
        retlw   1
        retlw   1
        retlw   0
        retlw   0
        retlw   0
        retlw   0
        retlw   0
        retlw   1
        retlw   1
        retlw   2
        retlw   3
        retlw   4
        retlw   5
        retlw   6
        retlw   7
        retlw   8
        retlw   10
        retlw   11
        retlw   12
        retlw   14


; ---- the bus at 100 kHz

wait_bus
        btfss   PIR1,SSPIF
        goto    wait_bus
        bcf     PIR1,SSPIF
        return

bus_start
        bsf     STATUS,RP0
        bsf     SSPCON2,SEN
        bcf     STATUS,RP0
        goto    wait_bus

bus_stop
        bsf     STATUS,RP0
        bsf     SSPCON2,PEN
        bcf     STATUS,RP0
        goto    wait_bus

bus_send                        ; W
        movwf   SSPBUF
        goto    wait_bus

; ---- the LCD through the backpack: every half byte is written three times, with E low, high and low again

lcd_half                        ; the high half of W, with RS from flags
        andlw   0xf0
        iorlw   LIGHT
        btfsc   flags,0
        iorlw   0x01
        movwf   value
        call    bus_start
        movlw   LCD
        call    bus_send
        movf    value,w
        call    bus_send
        movf    value,w
        iorlw   ENABLE
        call    bus_send
        movf    value,w
        call    bus_send
        goto    bus_stop

lcd_byte                        ; W, then wait for the controller
        movwf   index
        call    lcd_half
        swapf   index,w
        call    lcd_half
        movlw   1
        goto    pause

lcd_command
        bcf     flags,0
        goto    lcd_byte

lcd_char
        bsf     flags,0
        goto    lcd_byte

pause                           ; W milliseconds, at 4 MHz
        movwf   wait2
pause1  movlw   250
        movwf   wait1
pause2  nop
        decfsz  wait1,f
        goto    pause2
        decfsz  wait2,f
        goto    pause1
        return

; ---- the OLED

oled_commands                   ; the bytes of the table oled_setup, after a control byte 00
        call    bus_start
        movlw   OLED
        call    bus_send
        movlw   0x00
        call    bus_send
        clrf    index
oled_next
        movf    index,w
        call    oled_setup
        call    bus_send
        incf    index,f
        movf    index,w
        xorlw   oled_setup_end - oled_setup - 1
        btfss   STATUS,Z
        goto    oled_next
        goto    bus_stop

; ---- the program

main
        clrf    PORTB
        bsf     STATUS,RP0
        movlw   0x18            ; SCL and SDA belong to the MSSP
        movwf   TRISC
        movlw   9               ; 4 MHz / (4 * (9 + 1)) = 100 kHz
        movwf   SSPADD
        bcf     STATUS,RP0
        movlw   0x28            ; I2C master
        movwf   SSPCON
        clrf    phase
        clrf    count
        clrf    count+1
        clrf    count+2
        clrf    count+3

        movlw   50              ; the LCD wakes up
        call    pause
        bcf     flags,0
        movlw   0x30            ; into four bits, as the data sheet says
        call    lcd_half
        movlw   5
        call    pause
        movlw   0x30
        call    lcd_half
        movlw   1
        call    pause
        movlw   0x30
        call    lcd_half
        movlw   0x20
        call    lcd_half
        movlw   0x28            ; two lines
        call    lcd_command
        movlw   0x0c            ; on, no cursor
        call    lcd_command
        movlw   0x01            ; clear
        call    lcd_command
        movlw   2
        call    pause
        clrf    index+0
        clrf    column
show_text
        movf    column,w
        call    text
        iorlw   0
        btfsc   STATUS,Z
        goto    text_done
        call    lcd_char
        incf    column,f
        goto    show_text
text_done
        call    oled_commands

picture
        call    bus_start      ; the whole memory, slice by slice, as the addressing mode is horizontal
        movlw   OLED
        call    bus_send
        movlw   0x40
        call    bus_send
        clrf    slice
page_loop
        clrf    column
column_loop
        movf    column,w
        addwf   phase,w
        andlw   63
        call    wave
        movwf   dot
        rrf     dot,w           ; its slice is the row divided by 8
        movwf   value
        rrf     value,f
        rrf     value,w
        andlw   3
        xorwf   slice,w
        movlw   0
        btfss   STATUS,Z
        goto    put_column
        movf    dot,w           ; one bit for the row within the slice
        andlw   7
        movwf   value
        movlw   1
bit_loop
        movf    value,f
        btfsc   STATUS,Z
        goto    put_column
        movwf   dot
        addwf   dot,w
        decf    value,f
        goto    bit_loop
put_column
        call    bus_send
        incf    column,f
        btfss   column,7
        goto    column_loop
        incf    slice,f
        btfss   slice,2
        goto    page_loop
        call    bus_stop
        incf    phase,f

        movlw   0x80 | 0x40     ; the second line: the number of pictures
        call    lcd_command
        movlw   3               ; count up in decimal, from the last digit
        movwf   index
        movlw   count
        addlw   3
        movwf   FSR
up      incf    INDF,f
        movf    INDF,w
        xorlw   10
        btfss   STATUS,Z
        goto    counted
        clrf    INDF
        decf    FSR,f
        decf    index,f
        btfss   index,7
        goto    up
counted
        movlw   count
        movwf   FSR
digits  movf    INDF,w
        addlw   '0'
        call    lcd_char
        incf    FSR,f
        movf    FSR,w
        xorlw   count + 4
        btfss   STATUS,Z
        goto    digits
        goto    picture

        end
