.section .rodata.u7_header,"a",%progbits
.balign 4
.global u7_header
u7_header:
.incbin "large30m.gba", 0, 0x2000
.global previous_sector
previous_sector:
.incbin "large16m.gba", 0, 4096
