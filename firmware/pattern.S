@ Game-like cartridge test, 256 KiB.
@ 0x0000-0x1fff: header and code. 0x2000-0x3ffff: data words written by
@ header.py, word i (absolute word index) = h(i), h(i) = v ^ (v >> 16),
@ v = i * 0x9e3779b1. The CPU recomputes h(i), so any wrong word is found.
@
@ A kernel copied to IWRAM tests three WAITCNT settings with sequential
@ (LDM) and random (LDRH) reads, then calls a Thumb routine that runs from
@ ROM with prefetch, like game code. The screen has four columns:
@ BIOS default 4/2, 3/1 + prefetch, 2/1 + prefetch, Thumb code in ROM.
@ Gray = not run, green = pass, red = fail.
@ Every test counts mismatches and keeps the first failing address and the
@ value read there (a word, or a halfword for the random test).
@ Bus markers: 0x1f10 + 2n before setting n starts, 0x1f16 before the
@ Thumb phase. Report, per column n: 0x1f40 + 2n, then the first failing
@ address (ROM base if none), ROM + 4 * mismatch count, ROM + 2 * low half
@ of the value read, ROM + 2 * high half. Then 0x1f80
@ once if anything failed, and endless reads of 0x1f00, which also stops
@ the WeAct burst log so the report stays in it.
.syntax unified
.set ROM, 0x08000000
.set DATA, 0x2000
.set END, 0x40000
.set HASH_K, 0x9e3779b1
.set GRAY, 0x4210
.set GREEN, 0x03e0
.set RED, 0x001f
.set RESULTS, 0x03007e00       @ per column (16 bytes): first address, count, value

.arm
.section .text
.global _start
_start:
    b boot
    .org 0xc0
boot:
    adr r0, kernel
    ldr r1, =0x03000000
    adr r2, kernel_end
copy:
    ldr r3, [r0], #4
    str r3, [r1], #4
    cmp r0, r2
    blo copy
    ldr pc, =0x03000000
    .ltorg

@ ---- IWRAM kernel: position independent, literals stay inside the copy ----
kernel:
    ldr sp, =0x03007d00
    mov r0, #0x04000000
    ldr r1, =0x0403             @ mode 3, BG2 enabled
    strh r1, [r0]
    mov r4, #0
gray:
    mov r0, r4
    ldr r1, =GRAY
    bl column
    add r4, r4, #1
    cmp r4, #4
    blo gray

    mov r9, #0                  @ setting index = column
settings:
    adr r0, waitcnt_table
    add r0, r0, r9, lsl #1
    ldrh r1, [r0]
    ldr r0, =0x04000204
    strh r1, [r0]
    ldr r0, =ROM + 0x1f10
    add r0, r0, r9, lsl #1
    ldrh r1, [r0]               @ phase marker on the bus
    bl seq_test                 @ r0 = first, r1 = count, r2 = value read
    mov r4, r0
    mov r5, r1
    mov r6, r2
    bl rand_test
    cmp r4, #0
    moveq r4, r0
    moveq r6, r2
    add r5, r5, r1
    bl report
    add r9, r9, #1
    cmp r9, #3
    blo settings

    ldr r0, =0x04000204
    ldr r1, =0x4014             @ WS0 3/1, prefetch: a common game setting
    strh r1, [r0]
    ldr r0, =ROM + 0x1f16
    ldrh r1, [r0]
    ldr r0, =ROM + DATA
    ldr r1, =(END - DATA) / 4
    mov r2, #DATA / 4
    ldr r3, =rom_check + 1
    mov lr, pc
    bx r3                       @ Thumb code fetched from ROM
    mov r4, r0
    mov r5, r1
    mov r6, r2
    bl report

    mov r9, #0                  @ report on the bus
    mov r8, #0                  @ any failure
summary:
    ldr r0, =ROM + 0x1f40
    add r0, r0, r9, lsl #1
    ldrh r1, [r0]
    ldr r2, =RESULTS
    add r2, r2, r9, lsl #4
    ldr r0, [r2]
    cmp r0, #0
    moveq r0, #ROM
    ldrh r1, [r0]
    ldr r0, [r2, #4]
    orr r8, r8, r0
    mov r0, r0, lsl #2
    add r0, r0, #ROM
    ldrh r1, [r0]
    ldr r3, [r2, #8]
    mov r0, r3, lsl #16
    mov r0, r0, lsr #15         @ 2 * low half
    add r0, r0, #ROM
    ldrh r1, [r0]
    mov r0, r3, lsr #16
    mov r0, r0, lsl #1          @ 2 * high half
    add r0, r0, #ROM
    ldrh r1, [r0]
    add r9, r9, #1
    cmp r9, #4
    blo summary
    cmp r8, #0
    ldrne r0, =ROM + 0x1f80
    ldrhne r1, [r0]
    ldr r0, =ROM + 0x1f00
marker:
    ldrh r1, [r0]
    b marker

@ r4 = first failing address (0 = none), r5 = count, r6 = value read there;
@ stores and colors column r9.
report:
    push {r4, lr}
    ldr r2, =RESULTS
    add r2, r2, r9, lsl #4
    str r4, [r2]
    str r5, [r2, #4]
    str r6, [r2, #8]
    ldr r1, =GREEN
    cmp r5, #0
    ldrne r1, =RED
    mov r0, r9
    bl column
    pop {r4, lr}
    bx lr

@ Sequential: LDM bursts of four words over the whole data region.
@ Returns r0 = first failing address (0 = none), r1 = mismatch count,
@ r2 = word read there.
.macro check reg
    mul r7, r6, r10
    eor r7, r7, r7, lsr #16
    cmp \reg, r7
    beq .Lok\@
    add r11, r11, #1
    cmp r12, #0
    moveq r12, r6, lsl #2
    addeq r12, r12, #ROM
    moveq r8, \reg
.Lok\@:
    add r6, r6, #1
.endm
seq_test:
    push {r4-r11, lr}
    ldr r4, =ROM + DATA
    ldr r5, =ROM + END
    mov r6, #DATA / 4
    ldr r10, =HASH_K
    mov r11, #0
    mov r12, #0
    mov r8, #0
1:  ldmia r4!, {r0-r3}
    check r0
    check r1
    check r2
    check r3
    cmp r4, r5
    blo 1b
    mov r0, r12
    mov r1, r11
    mov r2, r8
    pop {r4-r11, lr}
    bx lr

@ Random: 4096 LDRH at LCG-chosen halfwords of the data region.
@ Returns r0 = first failing address (0 = none), r1 = mismatch count,
@ r2 = halfword read there.
rand_test:
    push {r4-r11, lr}
    mov lr, #0                  @ value at the first failure
    ldr r4, =12345              @ LCG state
    ldr r5, =1664525
    ldr r6, =1013904223
    ldr r10, =HASH_K
    mov r9, #4096
    mov r11, #0                 @ count
    mov r12, #0                 @ first
1:  mla r7, r4, r5, r6
    mov r4, r7
    mov r8, r4, lsr #15         @ halfword index 0..0x1ffff
    cmp r8, #DATA / 2
    orrlo r8, r8, #DATA / 2     @ keep it inside the data region
    mov r0, r8, lsl #1
    add r0, r0, #ROM
    ldrh r1, [r0]
    mov r2, r8, lsr #1          @ word index
    mul r3, r2, r10
    eor r3, r3, r3, lsr #16
    tst r8, #1
    movne r3, r3, lsr #16
    mov r3, r3, lsl #16
    cmp r1, r3, lsr #16
    beq 2f
    add r11, r11, #1
    cmp r12, #0
    moveq r12, r0
    moveq lr, r1
2:  subs r9, r9, #1
    bne 1b
    mov r0, r12
    mov r1, r11
    mov r2, lr
    pop {r4-r11, lr}
    bx lr

@ r0 = column 0..3 (60 pixels wide), r1 = color.
column:
    push {r4-r6, lr}
    mov r2, #0x06000000
    mov r3, #120                @ 60 pixels * 2 bytes
    mul r4, r0, r3
    add r2, r2, r4
    mov r5, #160
1:  mov r6, #60
    mov r3, r2
2:  strh r1, [r3], #2
    subs r6, r6, #1
    bne 2b
    add r2, r2, #480
    subs r5, r5, #1
    bne 1b
    pop {r4-r6, lr}
    bx lr

waitcnt_table:
    .hword 0x0000               @ BIOS default: WS0 4/2, no prefetch
    .hword 0x4014               @ WS0 3/1, prefetch
    .hword 0x4018               @ WS0 2/1, prefetch
    .align 2
    .ltorg
kernel_end:

@ ---- Thumb routine executed from ROM ----
@ r0 = address, r1 = word count, r2 = first word index.
@ Returns r0 = first failing address (0 = none), r1 = mismatch count,
@ r2 = word read there.
.thumb
.align 2
rom_check:
    push {r4-r7, lr}
    mov r3, r8
    mov r4, r9
    push {r3, r4}
    ldr r7, =HASH_K
    movs r5, #0
    movs r6, #0
    mov r9, r5                  @ value at the first failure
1:  ldmia r0!, {r3}
    mov r8, r3
    movs r4, r2
    muls r4, r7, r4             @ v = i * K
    eors r3, r4                 @ word == v ^ (v >> 16)  <=>  word ^ v == v >> 16
    lsrs r4, r4, #16
    cmp r3, r4
    beq 2f
    adds r6, r6, #1
    cmp r5, #0
    bne 2f
    subs r5, r0, #4
    mov r9, r8
2:  adds r2, r2, #1
    subs r1, r1, #1
    bne 1b
    movs r0, r5
    movs r1, r6
    mov r2, r9
    pop {r3, r4}
    mov r8, r3
    mov r9, r4
    pop {r4-r7}
    pop {r3}
    bx r3
    .align 2
    .ltorg
.arm

    .org 0x1f00
    .hword 0x4754               @ pass marker
    .org 0x1f10
    .hword 0, 1, 2, 3           @ phase markers
    .org 0x1f40
    .hword 0, 1, 2, 3           @ report tags
    .org 0x1f80
    .hword 0x4641               @ fail marker
    .org END
