@ Startup for the homebrew test game. The header (0x04-0xbf) is filled by
@ header.py --no-data. Copies .iwram and .data to IWRAM, clears .bss and
@ calls main (Thumb, in ROM).
.syntax unified
.section .crt0, "ax"
.arm
.global _start
_start:
    b start
    .fill 0xbc, 1, 0
start:
.ifdef SNES_DISPLAY_DIAG
    @ Blue backdrop before copying the receiver into IWRAM.
    mov r0, #0x05000000
    mov r1, #0x7c00
    strh r1, [r0]
    mov r0, #0x04000000
    mov r1, #0
    strh r1, [r0]
.endif
    mov r0, #0x12               @ IRQ mode stack
    msr cpsr_c, r0
    ldr sp, =0x03007fa0
    mov r0, #0x1f               @ system mode stack
    msr cpsr_c, r0
    ldr sp, =0x03007f00
    ldr r0, =__iwram_lma
    ldr r1, =__iwram_start
    ldr r2, =__iwram_end
    bl copy
    ldr r0, =__data_lma
    ldr r1, =__data_start
    ldr r2, =__data_end
    bl copy
    ldr r1, =__bss_start
    ldr r2, =__bss_end
    mov r3, #0
1:  cmp r1, r2
    strlo r3, [r1], #4
    blo 1b
    ldr r3, =main
    mov lr, pc
    bx r3
2:  b 2b
copy:
    cmp r1, r2
    ldrlo r3, [r0], #4
    strlo r3, [r1], #4
    blo copy
    bx lr
    .ltorg

@ IRQ handler, called by the BIOS in ARM mode through 0x03007ffc.
@ Acknowledges IF and the BIOS flags used by VBlankIntrWait.
.section .iwram, "ax"
.arm
.global irq_handler
irq_handler:
    mov r0, #0x04000000
    add r0, r0, #0x200
    ldr r1, [r0]                @ IE | IF << 16
    and r1, r1, r1, lsr #16
    strh r1, [r0, #2]           @ acknowledge IF
    ldr r2, =0x03007ff8
    ldrh r3, [r2]
    orr r3, r3, r1
    strh r3, [r2]
    bx lr
    .ltorg
