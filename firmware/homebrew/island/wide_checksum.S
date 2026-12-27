/* Same word-wise checksum as island_frame_checksum(), unrolled for ARM7TDMI.
 * r0 = aligned pixels, r1 = word count (a multiple of 8), r2 = initial hash.
 */
.syntax unified
.section .iwram, "ax"
.arm
.align 2
.global island_wide_pixel_checksum
.type island_wide_pixel_checksum, %function
island_wide_pixel_checksum:
    push {r4-r11}
    ldr r3, =16777619
1:
    ldmia r0!, {r4-r11}
    .irp pixel, r4, r5, r6, r7, r8, r9, r10, r11
        eor \pixel, \pixel, r2
        mul r2, \pixel, r3
    .endr
    subs r1, r1, #8
    bne 1b
    mov r0, r2
    pop {r4-r11}
    bx lr
.size island_wide_pixel_checksum, . - island_wide_pixel_checksum
.ltorg
