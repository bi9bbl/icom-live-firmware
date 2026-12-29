/* Entry trampolines for the app's immutable factory read paths and UI update. */
.syntax unified
.arm
.section .text.entry,"ax"
#if MODEL == 705
#define PRIMARY 0x2005e3dc
#define SECONDARY 0x2005e69c
#define UPDATE 0x20095d60
#else
#define PRIMARY 0x20051ce8
#define SECONDARY 0x200520cc
#define UPDATE 0x20081e6c
#endif
.global original_read, alternate_read, frame
.type original_read, %function
original_read:
    push {r4-r8,r9,sl,lr}
    ldr pc, =PRIMARY
.type alternate_read, %function
alternate_read:
    push {r4-r8,r9,sl,lr}
    ldr pc, =SECONDARY
/* RTC reads stay native. Only the observed one-byte power control
 * transactions may reach the original transmitter. */
.global rtc_control
.type rtc_control, %function
rtc_control:
    cmp r2, #1
    bne refuse_rtc
#if MODEL == 705
    cmp r0, #0x1e
    bne refuse_rtc
    ldr r3, =0x200e3a6c
    cmp lr, r3
    beq clock_on
    ldr r3, =0x200e4534
    cmp lr, r3
    bne refuse_rtc
    ldrb r3, [r1]
    cmp r3, #0
    b clock_check
clock_on:
    ldrb r3, [r1]
    cmp r3, #0x20
clock_check:
    bne refuse_rtc
    mov r3, r2
    ldr pc, =0x200e3a20
#else
    ldr r3, =0x200ca83c
    cmp lr, r3
    beq clock_clear
    cmp r0, #0xf
    bne refuse_rtc
    ldr r3, =0x200ca85c
    cmp lr, r3
    beq clock_on
    ldr r3, =0x200cb27c
    cmp lr, r3
    bne refuse_rtc
    ldrb r3, [r1]
    cmp r3, #0xc0
    b clock_check
clock_clear:
    cmp r0, #0xd
    bne refuse_rtc
    ldrb r3, [r1]
    cmp r3, #0
    b clock_check
clock_on:
    ldrb r3, [r1]
    cmp r3, #0xe0
clock_check:
    bne refuse_rtc
    push {r4-r10,lr}
    ldr pc, =0x200ca740
#endif
refuse_rtc:
    mov r0, #0xfa
    bx lr
.type frame, %function
frame:
    push {r0-r3,r12,lr}
    bl notice
    pop {r0-r3,r12,lr}
#if MODEL == 705
    push {r4-r12,lr}
#else
    push {r2-r12,lr}
#endif
    ldr pc, =UPDATE
.ltorg
#if MODEL == 705
/* The first 64 KiB of the verified E141 font are packed on the card.
 * Stock scatter has already copied the byte stream to a temporary buffer.
 * Each flag byte describes eight literals or 12-bit offset/4-bit length pairs. */
.thumb
.global unpack_font
.thumb_func
unpack_font:
    push {r4-r7,lr}
    add r2,r1
next:
    ldrb r3,[r0],#1
    movs r4,#8
symbol:
    lsrs r3,#1
    bcs pair
    ldrb r5,[r0],#1
    strb r5,[r1],#1
    b done
pair:
    ldrb r5,[r0],#1
    ldrb r6,[r0],#1
    orr r5,r5,r6,lsl #8
    lsrs r6,#4
    adds r6,#3
    ubfx r5,r5,#0,#12
    subs r5,r1,r5
    subs r5,#1
more:
    ldrb r7,[r5],#1
    strb r7,[r1],#1
    subs r6,#1
    bne more
done:
    cmp r1,r2
    bhs exit
    subs r4,#1
    bne symbol
    b next
exit:
    pop {r4-r7,pc}
#endif
#ifdef LIVE_705
#include "sd57_channel.inc"
#include "sd57_name.inc"

/* These callbacks can run between panel updates. Record discontinuities
 * here, leaving alert creation and cleanup to the original tasks. */
.global sd57_detach, sd57_detect, sd57_mounted
.type sd57_detach, %function
sd57_detach:
    ldr r2, =media_lost
    mov r3, #1
    str r3, [r2]
    str r0, [r1, #8]
    ldr pc, =0x200418f4

.type sd57_detect, %function
sd57_detect:
    cmp r0, #0
    ldrne r1, =media_lost
    movne r2, #1
    strne r2, [r1]
    ldr pc, =0x20041914

.type sd57_mounted, %function
sd57_mounted:
    ldr r4, =0x204e7e8c
    ldr r4, [r4]
    cmp r4, #1
    ldrne r1, =media_lost
    movne r2, #1
    strne r2, [r1]
    mov r4, #0
    ldr pc, =0x20041a14
.ltorg
/* Enter after E141 validates the request and before any DMA setup. Keep
 * the original path until mount, including native card identification. */
.macro sd_block name, sector, resume, finish, writing
.global \name
.type \name, %function
\name:
    ldr r0, =pio_session
    ldr r0, [r0]
    cmp r0, #0
    bne 1f
    ldr r0, =0x204e7e8c
    ldr r0, [r0]
    cmp r0, #1
    beq 1f
    ldrb r0, [r4, #0x3c]
    ldr pc, =\resume
1:  mov r0, r4
    mov r1, r8
    mov r2, \sector
    mov r3, r7
    .if \writing
    orr r3, r3, #0x80000000
    .endif
    bl pio_transfer
    ldr pc, =\finish
.endm
sd_block sd19_read, r5, 0x202cd2d4, 0x202cd210, 0
sd_block sd19_write, r6, 0x202cf1c8, 0x202cf1bc, 1
.ltorg
/* E141 directory entry locked. Only bypass timestamp updates for a
 * matching fixed LIVE file. Rejoin the native unlock and error checks. */
.arm
.global sd18_close
.type sd18_close, %function
sd18_close:
    cmp r9, #0
    bne 1f
    ldr r3, [sp, #52]  /* saved caller of the directory update */
    mov r2, r6
    mov r1, r5
    mov r0, r4
    push {ip,lr}
    bl sd18_unchanged
    pop {ip,lr}
    cmp r0, #0
    addne pc, lr, #0xcc   /* 0x201e0424 */
1:  ldrb r0, [r5, #2]
    bx lr

/* Only reached after 10000 unsuccessful SD_INFO2 polls. The three
 * command paths resume at LR+16, clock disable at LR+4. On failure
 * reproduce the displaced MVN and continue into native cleanup. */
.arm
.global sd17_clock_wait
.type sd17_clock_wait, %function
sd17_clock_wait:
    push {r0-r3,ip,lr}
    uxth r1, lr
    movw ip, #0xa6a0
    cmp r1, ip
    moveq r0, r6
    movne r0, r4
    bl sd17_clock_poll
    cmp r0, #0
    pop {r0-r3,ip,lr}
    mvneq r1, #86
    bxeq lr
    tst lr, #0x80  /* DB20 vs A6A0, AAA0 and ABA0 */
    addeq pc, lr, #4
    add pc, lr, #16

#ifdef LIVE_DEVLOG
/* E141 resolves six alert lines with r2 as the loop index. Only replace
 * the first five SD error rows after the diagnostic has been published. */
.arm
.global sd_diagnostic_line
.type sd_diagnostic_line, %function
sd_diagnostic_line:
    cmp r1, #20
    bne 1f
    cmp r2, #4
    bhi 1f
    ldr r3, =devlog_alert
    ldrb ip, [r3]
    cmp ip, #0
    addne r0, r3, r2, lsl #4
    bxne lr
1:  ldr pc, =0x20373144
.ltorg
#endif
#endif
.section .note.GNU-stack,"",%progbits
