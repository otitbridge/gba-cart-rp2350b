@ Large-ROM cartridge test for the firmware's large-ROM mode: 1 MiB, or
@ another size (a multiple of 4 KiB, a power of two or not) with
@ -DROM_END=size -DRAND_SHIFT=n, where 2^(32 - n) is the smallest power of
@ two not below size / 2.
@ 0x00000-0x01fff: header and code. 0x02000 to the end: data words written by
@ header.py, word i (absolute word index) = h(i), h(i) = v ^ (v >> 16),
@ v = i * 0x9e3779b1. The WeAct answers 0x00000-0x3ffff (the SRAM part)
@ from SRAM and the rest (the flash part) from its QSPI flash, which is only
@ fast enough with the WS2 mirror at 0x0c000000 set to 8/8.
@
@ WAITCNT 0x4314: WS0 3/1 with prefetch (code, SRAM part), WS2 8/8. Seven
@ tests run in rounds, again and again, one screen band each:
@ 1. SRAM part through 0x08000000 from IWRAM code: LDM sweep, 4096 LDRH.
@ 2. Flash part through 0x0c000000 from IWRAM code: LDM sweep, 4096 LDRH.
@ 3. Flash part copied by DMA3 into EWRAM, 4 KiB at a time, then checked.
@ 4. Thumb code running from ROM (SRAM part) reads the flash part word by
@    word, so code bursts and flash bursts alternate.
@ 5. The same Thumb code reads the SRAM part instead (no flash bursts).
@ 6. IWRAM code reads one word from the SRAM part, then one from the flash
@    part, and so on: the parts alternate without code bursts.
@ 7. Test 4 with the GBA prefetch off (WAITCNT 0x0314).
@ Band colors: gray = not run yet, yellow = running (almost white on the
@ DS), green = no mismatch so far, red = a mismatch. Each band shows four
@ hex numbers: mismatch count over all rounds, first failing ROM offset
@ (0 = none), the value read there, and the word at that offset read again
@ after the test. Bottom: rounds done.
@ Bus markers: 0x1f10 + 2n before test n, 0x1f20 after each round.
.syntax unified
.set ROM, 0x08000000
.set ROM2, 0x0c000000
.set DATA, 0x2000
.set SPLIT, 0x40000
#ifndef ROM_END
#define ROM_END 0x100000
#define RAND_SHIFT 13
#endif
.set END, ROM_END
.if END & 0xfff
.error "ROM_END must be a multiple of 4 KiB"
.endif
.set HASH_K, 0x9e3779b1
.set TESTS, 7
.set GRAY, 0x4210
.set GREEN, 0x03e0
.set RED, 0x001f
.set YELLOW, 0x03ff
.set BLACK, 0x0000
.set WHITE, 0x7fff
.set EWRAM, 0x02000000
.set RESULTS, 0x03007e00       @ per test (16 bytes): first offset, count, value, re-read
.set ROUNDS, 0x03007e80

@ Compare word \reg with h(\idx); r10 = HASH_K, r11 = count, r12 = first
@ failing ROM offset, r8 = value there. Uses r7.
.macro checkw reg, idx
    mul r7, \idx, r10
    eor r7, r7, r7, lsr #16
    cmp \reg, r7
    beq .Lok\@
    add r11, r11, #1
    cmp r12, #0
    moveq r12, \idx, lsl #2
    moveq r8, \reg
.Lok\@:
.endm

.arm
.section .text
.global _start
_start:
    b boot
    .org 0xc0
boot:
    ldr r0, =kernel
    ldr r1, =0x03000000
    ldr r2, =kernel_end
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
    ldr r0, =0x04000204
    ldr r1, =0x4314             @ WS0 3/1, WS2 8/8, prefetch
    strh r1, [r0]
    ldr r0, =RESULTS
    mov r1, #0
    mov r2, #(ROUNDS + 4 - RESULTS) / 4
1:  str r1, [r0], #4
    subs r2, r2, #1
    bne 1b
    mov r4, #0
gray:
    mov r0, r4
    ldr r1, =GRAY
    bl band
    add r4, r4, #1
    cmp r4, #TESTS
    blo gray
    mov r0, #TESTS
    ldr r1, =BLACK
    bl band                     @ bottom band for the round count

round:
    mov r9, #0
next_test:
    mov r0, r9
    ldr r1, =YELLOW
    bl band
    ldr r0, =ROM + 0x1f10
    add r0, r0, r9, lsl #1
    ldrh r1, [r0]               @ phase marker on the bus
    adr r0, tests
    ldr r1, [r0, r9, lsl #2]
    add r1, r1, r0              @ the table holds offsets from `tests`
    mov lr, pc
    bx r1
    bl record
    add r9, r9, #1
    cmp r9, #TESTS
    blo next_test
    ldr r0, =ROUNDS
    ldr r2, [r0]
    add r2, r2, #1
    str r2, [r0]
    mov r0, #TESTS
    ldr r1, =BLACK
    bl band                     @ clear the old count first
    ldr r0, =ROUNDS
    ldr r2, [r0]
    mov r0, #2
    mov r1, #TESTS * 20 + 5
    ldr r3, =WHITE
    bl draw_hex
    ldr r0, =ROM + 0x1f20
    ldrh r1, [r0]               @ round marker on the bus
    b round

tests:
    .word test_sram - tests, test_flash - tests, test_dma - tests, test_thumb_flash - tests
    .word test_thumb_sram - tests, test_alternate - tests, test_thumb_noprefetch - tests

@ Tests return r0 = first failing ROM offset (0 = none), r1 = mismatch
@ count, r2 = value read there.
test_sram:
    push {r4, r5, lr}
    ldr r0, =ROM + DATA
    ldr r1, =ROM + SPLIT
    mov r2, #DATA / 4
    bl seq_test
    push {r0-r2}
    ldr r0, =ROM
    mov r1, #15                 @ halfword index below 0x20000
    mov r2, #DATA / 2
    ldr r3, =SPLIT / 2
    bl rand_test
    pop {r3-r5}
    bl merge
    pop {r4, r5, lr}
    bx lr

test_flash:
    push {r4, r5, lr}
    ldr r0, =ROM2 + SPLIT
    ldr r1, =ROM2 + END
    ldr r2, =SPLIT / 4
    bl seq_test
    push {r0-r2}
    ldr r0, =ROM2
    mov r1, #RAND_SHIFT         @ halfword index below the power of two above END / 2
    ldr r2, =SPLIT / 2
    ldr r3, =END / 2
    bl rand_test
    pop {r3-r5}
    bl merge
    pop {r4, r5, lr}
    bx lr

@ r0-r2 = this result, r3-r5 = an earlier one; the earlier first failure wins.
merge:
    cmp r3, #0
    movne r0, r3
    movne r2, r5
    add r1, r1, r4
    bx lr

@ DMA3 copies 4 KiB of the flash part (WS2 8/8, 32-bit) into EWRAM; the CPU
@ then checks the copy.
test_dma:
    push {r4-r11, lr}
    ldr r4, =SPLIT
    ldr r10, =HASH_K
    mov r11, #0
    mov r12, #0
    mov r8, #0
1:  ldr r0, =0x040000d4
    ldr r1, =ROM2
    add r1, r1, r4
    str r1, [r0]                @ source
    ldr r1, =EWRAM
    str r1, [r0, #4]            @ destination
    ldr r1, =0x84000400         @ enable, 32-bit, start now, 1024 words
    str r1, [r0, #8]
    nop
    nop
    ldr r3, =EWRAM
    mov r6, r4, lsr #2          @ word index
    mov r2, #1024
2:  ldr r0, [r3], #4
    checkw r0, r6
    add r6, r6, #1
    subs r2, r2, #1
    bne 2b
    add r4, r4, #4096
    ldr r5, =END
    cmp r4, r5
    blo 1b
    mov r0, r12
    mov r1, r11
    mov r2, r8
    pop {r4-r11, lr}
    bx lr

test_thumb_flash:
    ldr r0, =ROM2 + SPLIT
    ldr r1, =(END - SPLIT) / 4
    ldr r2, =SPLIT / 4
    b thumb_check

test_thumb_sram:
    ldr r0, =ROM + DATA
    ldr r1, =(SPLIT - DATA) / 4
    mov r2, #DATA / 4
    b thumb_check

test_thumb_noprefetch:
    push {r4, lr}
    ldr r3, =0x04000204
    ldr r0, =0x0314             @ prefetch off
    strh r0, [r3]
    bl test_thumb_flash
    ldr r3, =0x04000204
    ldr r4, =0x4314
    strh r4, [r3]
    pop {r4, lr}
    bx lr

@ Calls the Thumb routine in ROM; its failing address becomes a ROM offset.
thumb_check:
    push {lr}
    ldr r3, =rom_check + 1
    mov lr, pc
    bx r3                       @ Thumb code fetched from ROM
#if ROM_END > 0x1000000
    bic r0, r0, #0xfe000000     @ retain offset bit 24 for U6
#else
    bic r0, r0, #0xff000000     @ 0x08xxxxxx or 0x0cxxxxxx -> offset (0 stays 0)
#endif
    pop {lr}
    bx lr

@ One word from the SRAM part, then one from the flash part, repeated over
@ the SRAM data region and the first 248 KiB of the flash part.
test_alternate:
    push {r4-r11, lr}
    ldr r4, =ROM + DATA
    ldr r5, =ROM2 + SPLIT
    mov r6, #DATA / 4           @ SRAM-part word index
    ldr r3, =SPLIT / 4          @ flash-part word index
    ldr r9, =(SPLIT - DATA) / 4
    ldr r10, =HASH_K
    mov r11, #0
    mov r12, #0
    mov r8, #0
1:  ldr r0, [r4], #4
    ldr r1, [r5], #4
    checkw r0, r6
    checkw r1, r3
    add r6, r6, #1
    add r3, r3, #1
    subs r9, r9, #1
    bne 1b
    mov r0, r12
    mov r1, r11
    mov r2, r8
    pop {r4-r11, lr}
    bx lr

@ r9 = test, r0-r2 = this round's result. Accumulates; at the first failure
@ also reads the word at that offset again. Colors the band and prints
@ count, first offset, value and re-read word.
record:
    push {r4, r5, lr}
    ldr r3, =RESULTS
    add r3, r3, r9, lsl #4
    ldr r4, [r3]
    cmp r4, #0
    bne 1f
    cmp r0, #0
    beq 1f
    str r0, [r3]
    str r2, [r3, #8]
    bic r4, r0, #3
    cmp r4, #SPLIT
    addlo r4, r4, #ROM
    addhs r4, r4, #ROM2
    ldr r4, [r4]
    str r4, [r3, #12]
1:  ldr r4, [r3, #4]
    add r4, r4, r1
    str r4, [r3, #4]
    ldr r1, =GREEN
    cmp r4, #0
    ldrne r1, =RED
    mov r0, r9
    bl band
    ldr r4, =RESULTS
    add r4, r4, r9, lsl #4
    mov r5, #20
    mul r5, r9, r5
    add r5, r5, #5              @ y
    mov r0, #2
    mov r1, r5
    ldr r2, [r4, #4]
    ldr r3, =BLACK
    bl draw_hex
    mov r0, #62
    mov r1, r5
    ldr r2, [r4]
    ldr r3, =BLACK
    bl draw_hex
    mov r0, #122
    mov r1, r5
    ldr r2, [r4, #8]
    ldr r3, =BLACK
    bl draw_hex
    mov r0, #182
    mov r1, r5
    ldr r2, [r4, #12]
    ldr r3, =BLACK
    bl draw_hex
    pop {r4, r5, lr}
    bx lr

@ Sequential: LDM bursts of four words from r0 up to r1; r2 = word index at r0.
seq_test:
    push {r4-r11, lr}
    mov r4, r0
    mov r5, r1
    mov r6, r2
    ldr r10, =HASH_K
    mov r11, #0
    mov r12, #0
    mov r8, #0
1:  ldmia r4!, {r0-r3}
    checkw r0, r6
    add r6, r6, #1
    checkw r1, r6
    add r6, r6, #1
    checkw r2, r6
    add r6, r6, #1
    checkw r3, r6
    add r6, r6, #1
    cmp r4, r5
    blo 1b
    mov r0, r12
    mov r1, r11
    mov r2, r8
    pop {r4-r11, lr}
    bx lr

@ Random: 4096 LDRH. r0 = base address (ROM or ROM2), r1 = shift that
@ leaves the halfword index below a power of two, r2 = lowest halfword index
@ (a power of two; smaller indexes get it ORed in), r3 = end (halfwords):
@ an index at or past it drops by half the power of two, back inside.
rand_test:
    push {r4-r11, lr}
    mov r9, r0                  @ base
    mov r5, r1                  @ shift
    mov r6, r2                  @ lowest index
    mov r0, #0x80000000
    mov r0, r0, lsr r5          @ half the index range
    push {r0, r3}               @ [sp] = half the range, [sp, #4] = end
    ldr r4, =12345              @ LCG state
    ldr r10, =HASH_K
    mov r11, #0                 @ count
    mov r12, #0                 @ first
    mov lr, #0                  @ value at the first failure
    mov r3, #4096
1:  ldr r0, =1664525
    ldr r1, =1013904223
    mla r7, r4, r0, r1
    mov r4, r7
    mov r8, r4, lsr r5          @ halfword index
    ldr r0, [sp, #4]
    cmp r8, r0
    ldrhs r1, [sp]
    subhs r8, r8, r1
    cmp r8, r6
    orrlo r8, r8, r6
    mov r0, r8, lsl #1          @ ROM offset
    ldrh r1, [r9, r0]
    mov r2, r8, lsr #1          @ word index
    mul r7, r2, r10
    eor r7, r7, r7, lsr #16
    tst r8, #1
    movne r7, r7, lsr #16
    mov r7, r7, lsl #16
    cmp r1, r7, lsr #16
    beq 2f
    add r11, r11, #1
    cmp r12, #0
    moveq r12, r0
    moveq lr, r1
2:  subs r3, r3, #1
    bne 1b
    add sp, sp, #8
    mov r0, r12
    mov r1, r11
    mov r2, lr
    pop {r4-r11, lr}
    bx lr

@ r0 = band 0..7 (20 pixels high, full width), r1 = color. The last row of
@ a band is a black separator.
band:
    mov r2, #0x06000000
    ldr r3, =20 * 480
    mla r2, r0, r3, r2
    ldr r3, =19 * 240
1:  strh r1, [r2], #2
    subs r3, r3, #1
    bne 1b
    mov r1, #0
    mov r3, #240
2:  strh r1, [r2], #2
    subs r3, r3, #1
    bne 2b
    bx lr

@ Eight hex digits of r2 at (r0, r1) in color r3, 3x5 glyphs doubled to
@ 6x10, 7 pixels apart.
draw_hex:
    push {r4-r11, lr}
    mov r4, r0
    mov r5, r1
    mov r6, r2
    mov r11, r3
    mov r7, #8
    adr r8, font
1:  mov r0, r6, lsr #28
    mov r0, r0, lsl #1
    ldrh r9, [r8, r0]           @ rows top to bottom in bits 14..0
    mov r6, r6, lsl #4
    mov r1, #0                  @ row
2:  mov r2, #0                  @ column in the glyph
3:  add r3, r1, r1, lsl #1
    add r3, r3, r2
    rsb r3, r3, #14
    mov r0, r9, lsr r3
    tst r0, #1
    beq 4f
    add r0, r5, r1, lsl #1      @ y + 2 * row
    mov r3, #240
    mul r10, r0, r3
    add r10, r10, r4
    add r10, r10, r2, lsl #1    @ + x + 2 * column
    mov r10, r10, lsl #1
    add r10, r10, #0x06000000
    strh r11, [r10]
    strh r11, [r10, #2]
    add r10, r10, #480
    strh r11, [r10]
    strh r11, [r10, #2]
4:  add r2, r2, #1
    cmp r2, #3
    blo 3b
    add r1, r1, #1
    cmp r1, #5
    blo 2b
    add r4, r4, #7
    subs r7, r7, #1
    bne 1b
    pop {r4-r11, lr}
    bx lr

font:                           @ 0-9, A-F: five rows of three bits
    .hword 0b111101101101111, 0b010110010010111, 0b111001111100111, 0b111001111001111
    .hword 0b101101111001001, 0b111100111001111, 0b111100111101111, 0b111001001010010
    .hword 0b111101111101111, 0b111101111001111, 0b010101111101101, 0b110101110101110
    .hword 0b111100100100111, 0b110101101101110, 0b111100111100111, 0b111100111100100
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

    .org 0x1f10
    .hword 0, 1, 2, 3, 4, 5, 6  @ phase markers
    .org 0x1f20
    .hword 0x524e               @ round marker
    .org DATA
    .org END
