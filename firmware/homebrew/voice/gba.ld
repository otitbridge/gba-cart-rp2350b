/* Keep only the boot stub on the Game Pak bus. The voice UI runs in IWRAM. */
ENTRY(_start)
MEMORY {
    ROM   (rx)  : ORIGIN = 0x08000000, LENGTH = 256K
    IWRAM (rwx) : ORIGIN = 0x03000000, LENGTH = 0x7e00
}
SECTIONS {
    .text : {
        KEEP(*(.crt0))
        . = ALIGN(4);
    } > ROM
    .iwram : {
        __iwram_start = .;
        *(.iwram*)
        *(.text*)
        *(.rodata*)
        . = ALIGN(4);
        __iwram_end = .;
    } > IWRAM AT > ROM
    __iwram_lma = LOADADDR(.iwram);
    .data : {
        __data_start = .;
        *(.data*)
        . = ALIGN(4);
        __data_end = .;
    } > IWRAM AT > ROM
    __data_lma = LOADADDR(.data);
    .bss (NOLOAD) : {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > IWRAM
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) }
}
