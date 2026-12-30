.section .rodata.probe,"a",%progbits
.balign 4
.global probe_rom
probe_rom:
.incbin PROBE_ROM_FILE
.global probe_end
probe_end:
