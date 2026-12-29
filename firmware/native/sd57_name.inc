/* E141 Live, ordinary channel name ENT only. Keep both copies on the
 * caller's stack across the native file wait, never in global scratch. */
.section .text,"ax"
.arm
.p2align 2

/* The bilingual keyboard encodes its private display pairs to UTF-8 in
 * place. Preserve the exact draft before conversion, even if the display
 * task has not rendered the last keystroke. Normal candidate selection and
 * length rejection return to the original keyboard continuation. E141
 * loads r6 from the pinned, eight-byte aligned literal at 0x20369c00. */
.global sd57_name_enter
.type sd57_name_enter, %function
sd57_name_enter:
    sub sp, sp, #16
    ldm r6, {r0-r3}
    stm sp, {r0-r3}
    mov r0, r6
    ldr ip, =0x203757dd
    blx ip
    cmp r0, #1
    addne sp, sp, #16
    ldrne pc, =0x20369ba8

    /* Pass the original two output slots to the native keyboard callback.
     * The return pair (stay, no action) is emitted below on failed save. */
    add r1, sp, #16
    add r0, r1, #4
    ldr ip, =0x20055ea4
    blx ip
    mov r4, r0
    ldrb r1, [sp, #20]
    cmp r4, #1
    cmpeq r1, #0
    ldmeq sp, {r0-r3}
    stmeq r6, {r0-r3}
    add sp, sp, #16
    ldreq pc, =0x20053e84
    ldr pc, =0x20053df8

/* E141 changes the decoded name before attempting a logical write.
 * Preserve its possibly unaligned contents and leave [sp] free for the
 * fifth argument to 0x2009bc20. Do not change the saved caller address
 * used by the existing 16-byte name-only write guard. */
.global sd57_name_copy
.type sd57_name_copy, %function
sd57_name_copy:
    sub sp, sp, #24
    str r0, [sp, #4]
    mov r1, r0
    add r0, sp, #8
    ldr ip, =0x202c9269
    blx ip
    ldr r0, [sp, #4]
    mov r1, r8
    mov r2, #16
    ldr lr, =0x20051384
    ldr pc, =0x202c9269

.global sd57_name_result
.type sd57_name_result, %function
sd57_name_result:
    cmn r0, #1
    addne sp, sp, #24
    movne r1, r7
    ldrne pc, =0x200513bc
    ldr r0, [sp, #4]
    add r1, sp, #8
    mov r2, #16
    ldr ip, =0x202c9269
    blx ip
    add sp, sp, #24
    mov r0, #1
    strb r0, [r6]
    mov r0, #0
    ldr pc, =0x200513d0
.ltorg
