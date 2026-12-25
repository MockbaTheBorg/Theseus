/* The memory map of the 68000 computer: the two EPROMs at 0, the two RAMs at 200000. */
MEMORY {
    rom (rx) : ORIGIN = 0x000000, LENGTH = 64K
    ram (rwx) : ORIGIN = 0x200000, LENGTH = 64K
}

SECTIONS {
    .text : {
        KEEP(*(.vectors))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(2);
    } > rom
    .data : {
        _data = .;
        *(.data .data.*)
        . = ALIGN(2);
        _edata = .;
    } > ram AT > rom
    _data_rom = LOADADDR(.data);
    .bss (NOLOAD) : {
        _bss = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(2);
        _ebss = .;
    } > ram
    .noinit (NOLOAD) : { *(.noinit .noinit.*) } > ram /* buffers that need no clearing at the start */
    _stack = ORIGIN(ram) + LENGTH(ram);
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
