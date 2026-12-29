/* E141 Live only. All continuations are ARM entries in the checked RAM image.
 * No shared pending slot: the allocator keeps the candidate in r4 until the
 * 83-byte record has been accepted, including while the file task runs. */
.section .text,"ax"
.arm
.p2align 2

.macro channel_entry name
.global sd57_\name
.type sd57_\name, %function
sd57_\name:
.endm

/* The cache tag is set before E141 asks for the record. A failed read must
 * neither unpack uninitialised stack bytes nor satisfy the next lookup. */
channel_entry read_result
    cmp r0, #0
    moveq r1, r5
    ldreq pc, =0x2009c164
    ldr r1, =0x203806ee
    movw r2, #0xffff
    strh r2, [r1]
    mov r0, #0
    ldr ip, =0x2009b884
    blx ip
    mov r3, r0
    ldr pc, =0x2009c114

/* Reject direct MW before overwriting the selected working record. */
channel_entry mw
    push {r0-r2, lr}
    bl sd57_channel_ready
    cmp r0, #0
    pop {r0-r2, lr}
    mvneq r0, #0
    bxeq lr
    push {r4-r8, lr}
    ldr pc, =0x2009c204

channel_entry mw_read
    ldr r1, =0x203806ee
    ldrh r1, [r1]
    movw r0, #0xffff
    cmp r1, r0
    mvneq r0, #0
    ldreq pc, =0x2009c2e4
    mov r1, r4
    ldr pc, =0x2009c228

/* Existing records, including the 16-byte name-only writer. Do not update
 * the group, skip flags or mode after a rejected write. Return -1 through
 * both wrappers; a successful call may return a pointer or a mode number. */
channel_entry write_result
    cmp r0, #0
    ldreq pc, =0x2009bd18
    movw r1, #0xffff
    strh r1, [r6]
    mvn r0, #0
    ldr pc, =0x2009bd44

channel_entry mode
    cmn r0, #1
    cmpne r4, #100
    ldr pc, =0x2009bd80

/* In an empty destination the ordinary offset helper requires a published
 * index. Instead use the native packer and the allocator's physical slot,
 * then join the existing metadata path only after a successful write.
 * E141's group 100 (special channels) never uses the ordinary allocator. */
channel_entry allocate
    ldr r1, [sp, #16]
    cmp r1, #100
    cmplo r6, #100
    cmplo r4, #500
    bhs .Lno_slot
    ldrh r1, [r0]
    movw r2, #0xffff
    cmp r1, r2
    bne .Lno_slot
    /* Cross-group moves verified this very slot before releasing it.
     * The 56-byte allocator frame contains its caller's LR at +52. */
    ldr r1, [sp, #52]
    ldr r2, =0x2009eec0
    cmp r1, r2
    beq .Lpublish
    bl sd57_channel_ready
    cmp r0, #0
    beq .Lno_slot
    sub sp, sp, #88
    /* Fresh scratch only. The stock packer leaves reserved bits and
     * mode-inapplicable fields untouched. Never save prior stack bytes. */
    mov r2, #0
    mov r3, #84
.Lclear_record:
    str r2, [sp, r3]
    subs r3, r3, #4
    bne .Lclear_record
    add r0, sp, #4
    ldr r1, =0x203e1f2e
    ldr ip, =0x2009a88c
    blx ip
    mov r2, #83
    mul r0, r4, r2
    add r1, sp, #4
    ldr ip, =0x2005e464
    blx ip
    add sp, sp, #88
    cmp r0, #0
    bne .Lno_slot
.Lpublish:
    ldr r1, [sp, #16]
    add r0, r5, r1, lsl #1
    strh r4, [r0]
    ldr r0, =0x203806ee
    strh r1, [r0]
    strb r6, [r0, #2]
    /* The native mode-cache tail expects the 0x2009bd4c saved registers. */
    ldr lr, =0x2009bebc
    push {r3, r4, r5, lr}
    mov r4, r6
    mov r5, r1
    ldr pc, =0x2009bd84
.Lno_slot:
    ldr r1, =0x203806ee
    movw r2, #0xffff
    strh r2, [r1]
    ldr pc, =0x2009be98

/* Do not change the selected destination or refresh a failed MW. */
channel_entry new_result
    cmp r0, #0
    ldrne pc, =0x2009c2e4
    strb r6, [r7, #1579]
    ldr pc, =0x2009c278

channel_entry edit_result
    cmn r0, #1
    ldreq pc, =0x2009c2e4
    ldr pc, =0x2009bba8

/* Both automatic first-vacancy callers consume the returned position.
 * Reserve -1 for refusal and suppress their normal success indications. */
channel_entry auto_result
    cmp r0, #0
    moveq r0, r4
    mvnne r0, #0
    ldr pc, =0x2009c3fc

channel_entry auto_key
    cmn r0, #1
    ldreq pc, =0x200842ec
    strh r0, [r4, #44]
    ldr pc, =0x200842d8

channel_entry auto_menu
    cmn r0, #1
    ldreq pc, =0x200a8484
    strh r0, [r5, #44]
    ldr pc, =0x200a846c

/* Copy/move also use the allocator. Neither may index metadata with 0xffff
 * on refusal. Only the new-slot allocator returns 1 to indicate failure. */
channel_entry copy_read
    ldr r0, =0x203806ee
    ldrh r0, [r0]
    movw r1, #0xffff
    cmp r0, r1
    ldreq pc, =0x2009e954
    add r4, r4, r9, lsl #1
    ldr pc, =0x2009e8a0

channel_entry copy_existing
    cmn r0, #1
    ldreq pc, =0x2009e954
    cmp r5, #100
    ldr pc, =0x2009e8e0

channel_entry copy_result
    cmp r0, #0
    ldrne pc, =0x2009e954
    cmp r5, #100
    ldr pc, =0x2009e8e0

/* E141 normally releases the source before attempting the record write.
 * Cross-group moves keep the same physical record. Confirm the unmodified
 * 83 bytes through the ordinary SD service before touching either list.
 * Same-group reordering only needs the mount check. */
channel_entry move
    push {r0-r3, ip, lr}
    bl sd57_channel_ready
    cmp r0, #0
    beq .Lrefuse_move
    ldm sp, {r0-r3}
    cmp r0, r2
    beq .Lmove
    cmp r0, #100
    cmplo r1, #100
    cmplo r2, #100
    cmplo r3, #100
    bhs .Lrefuse_move
    mov ip, #100
    mla r1, r2, ip, r3
    ldr r0, =0x206c0e24
    add r1, r0, r1, lsl #1
    ldrh r1, [r1]
    cmp r1, #500
    bhs .Lrefuse_move
    sub sp, sp, #88
    mov r2, #83
    mul r0, r1, r2
    str r0, [sp, #84]
    mov r1, sp
    ldr ip, =0x2005e3d8
    blx ip
    cmp r0, #0
    bne .Lmove_checked
    ldr r0, [sp, #84]
    mov r1, sp
    mov r2, #83
    ldr ip, =0x2005e464
    blx ip
.Lmove_checked:
    add sp, sp, #88
    cmp r0, #0
    bne .Lrefuse_move
.Lmove:
    pop {r0-r3, ip, lr}
    push {r0-r11, lr}
    ldr pc, =0x2009ea7c
.Lrefuse_move:
    pop {r0-r3, ip, lr}
    mvn r0, #0
    bx lr

/* Only the move caller of the removal routine may put the just-verified
 * slot at the front. The matching allocation immediately restores the old
 * head. Ordinary deletes retain the native append-to-tail operation. */
channel_entry release
    ldr r1, [sp, #16]
    ldr r2, [sp, #60]
    ldr ip, =0x2009eeb4
    cmp r2, ip
    ldrne pc, =0x2009e728
    ldrh r2, [r1]
    strh r5, [r1]
    add r0, r8, r5, lsl #1
    strh r2, [r0]
    ldr pc, =0x2009e754

channel_entry move_result
    cmp r0, #0
    ldrne pc, =0x2009ecd4
    ldr r0, [sp, #24]
    ldr pc, =0x2009eec4

.purgem channel_entry
.ltorg
