; Lights for an 87C51 that runs from its own EPROM. Port 1 drives eight LEDs, which light on a low level.
; A timer interrupt moves the light every 60 ms. The button at INT0 chooses the next of four patterns, and
; the serial port tells its number: 9600 baud with a crystal of 11.0592 MHz.
; Assemble with: sdas8051 -plosgff lights.asm && sdld -i lights
        .module lights
        .area   CODE (ABS,CODE)

LEDS    = 0x90          ; port 1
PATTERN = 0x30          ; 0 to 3
PLACE   = 0x31          ; step of the pattern
TICKS   = 0x32          ; until the next step

        .org    0x0000
        ljmp    start
        .org    0x0003          ; INT0, the button
        ljmp    button
        .org    0x000B          ; timer 0
        ljmp    tick

        .org    0x0030
start:  mov     sp, #0x40
        mov     PATTERN, #0
        mov     PLACE, #0
        mov     TICKS, #6
        mov     tmod, #0x21     ; timer 1 for the baud rate, timer 0 with 16 bits
        mov     th1, #0xFD      ; 11.0592 MHz / 12 / 32 / 3 = 9600
        mov     tl1, #0xFD
        mov     scon, #0x50
        mov     tcon, #0x51     ; both timers run; INT0 works on an edge
        setb    ti
        mov     ie, #0x83
        mov     dptr, #hello
        acall   text
idle:   orl     pcon, #1        ; sleep until the next interrupt
        mov     a, PATTERN
        cjne    a, 0x33, news   ; has the button changed it?
        sjmp    idle
news:   mov     0x33, a
        mov     dptr, #word
        acall   text
        mov     a, 0x33
        add     a, #'1
        acall   char
        mov     a, #13
        acall   char
        mov     a, #10
        acall   char
        sjmp    idle

text:   clr     a
        movc    a, @a+dptr
        jz      done
        acall   char
        inc     dptr
        sjmp    text
char:   jnb     ti, char
        clr     ti
        mov     sbuf, a
done:   ret

button: push    acc
        push    psw
        mov     a, PATTERN
        inc     a
        anl     a, #3
        mov     PATTERN, a
        mov     PLACE, #0
        pop     psw
        pop     acc
        reti

tick:   mov     th0, #0xDC      ; 10 ms
        mov     tl0, #0x00
        djnz    TICKS, quiet
        mov     TICKS, #6
        push    acc
        push    psw
        push    dpl
        push    dph
        mov     dptr, #lights
        mov     a, PATTERN      ; sixteen steps in each pattern
        swap    a
        orl     a, PLACE
        movc    a, @a+dptr
        cpl     a
        mov     LEDS, a
        mov     a, PLACE
        inc     a
        anl     a, #15
        mov     PLACE, a
        pop     dph
        pop     dpl
        pop     psw
        pop     acc
quiet:  reti

lights: .db     0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x80,0x40,0x20,0x10,0x08,0x04,0x02,0x01
        .db     0x81,0x42,0x24,0x18,0x18,0x24,0x42,0x81,0x81,0x42,0x24,0x18,0x18,0x24,0x42,0x81
        .db     0x01,0x03,0x07,0x0F,0x1F,0x3F,0x7F,0xFF,0xFE,0xFC,0xF8,0xF0,0xE0,0xC0,0x80,0x00
        .db     0x55,0xAA,0x55,0xAA,0x55,0xAA,0x55,0xAA,0xF0,0x0F,0xF0,0x0F,0xF0,0x0F,0xF0,0x0F
hello:  .ascii  "87C51 lights"
        .db     13,10,0
word:   .ascii  "Pattern "
        .db     0
