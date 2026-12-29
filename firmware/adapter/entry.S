/* IC-705 E141. BOOT.BIN enters in ARM state, MMU and interrupts off.
 * Keep the stack and the whole adapter above the factory transfer. */
    .syntax unified
    .arm
    .section .text.start,"ax"
    .global _start
_start:
    cpsid if
    ldr sp, =__stack_top
    ldr r0, =__bss_start
    ldr r1, =__bss_end
    mov r2, #0
1:  cmp r0, r1
    strlo r2, [r0], #4
    blo 1b
    bl adapter_main
2:  wfi
    b 2b

    .global factory_entry
factory_entry:
    cpsid if
    dsb sy
    mov r1, #0
    mcr p15, 0, r1, c7, c5, 0   @ invalidate I-cache and branch predictor
    mcr p15, 0, r1, c7, c5, 6
    mcr p15, 0, r0, c12, c0, 0  @ VBAR = verified application base
    dsb sy
    isb
    ldr sp, =0x2084b000
    ldr lr, =0x1800010c
    bx r0
