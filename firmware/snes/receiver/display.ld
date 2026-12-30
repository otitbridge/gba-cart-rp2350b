/* Cartridge image for the WeAct ROM slot (boot below control header). */
ENTRY(_start)
MEMORY {
    ROM   (rx)  : ORIGIN = 0x08000000, LENGTH = 0xf00
    IWRAM (rwx) : ORIGIN = 0x03000000, LENGTH = 0x7e00
}
PHDRS {
    boot PT_LOAD FLAGS(5);
    code PT_LOAD FLAGS(5);
    ram PT_LOAD FLAGS(6);
}
SECTIONS {
    .text : {
        KEEP(*(.crt0))
        . = ALIGN(4);
    } > ROM :boot
    .iwram : {
        __iwram_start = .;
        *(.iwram*)
        *(.text*) *(.rodata*)
        . = ALIGN(4);
        __iwram_end = .;
    } > IWRAM AT > ROM :code
    __iwram_lma = LOADADDR(.iwram);
    .data : {
        __data_start = .;
        *(.data*)
        . = ALIGN(4);
        __data_end = .;
    } > IWRAM AT > ROM :ram
    __data_lma = LOADADDR(.data);
    .bss (NOLOAD) : {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > IWRAM :ram
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) }
}
