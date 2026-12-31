@ The firmware runs from SRAM (copy_to_ram): only .flashdata sections stay
@ in the flash, read through the untranslated alias (main.c FLASH_PHYS).
@ The SRAM-only bench keeps them in .rodata.
#ifdef CART_TIMING_BENCH
.section .rodata.cart_rom,"a",%progbits
#else
.section .flashdata.cart_rom,"a",%progbits
#endif
.global test_rom
test_rom:
#ifdef CART_TIMING_BENCH
.incbin "pattern.gba", 0, 0x2000
#elif defined(BME280_CART)
.incbin "weather.gba"
.if (. - test_rom) > 0x3f000
.error "weather ROM overlaps sensor data"
.endif
.space 0x40000 - (. - test_rom)
#else
.incbin "pattern.gba"
#endif

@ Reserved in the UF2 so the loader pre-erases it. One pre-erased page per boot.
#ifdef CART_TIMING_BENCH
.section .rodata.cart_log,"a",%progbits
#else
.section .flashdata.cart_log,"a",%progbits
#endif
.balign 4096
.global cart_log
cart_log:
#ifdef CART_TIMING_BENCH
.fill 4096,1,0xff  @ the SRAM-only bench never writes logs
#else
.fill 262144,1,0xff
#endif
