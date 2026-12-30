.section .rodata.receiver,"a",%progbits
.balign 4
.global receiver_boot
receiver_boot:
.incbin "display.gba"
.global receiver_end
receiver_end:
