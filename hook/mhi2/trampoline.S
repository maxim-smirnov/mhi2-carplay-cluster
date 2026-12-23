/*
 * Jump from the driver's packet handler to capture_packet() in detour.c.
 *
 * Copied to an anonymous RX page. All addressing is relative to this template;
 * the two literals are filled before it becomes executable. No relocations.
 * At 0x1340c r8 is still packet_obj. Capture after control-session/marker
 * checks, before the switch clobbers r8. Replay both displaced instructions.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
    .syntax unified
    .arm
    .fpu neon
    .text
    .balign 4
    .global mhi2_trampoline_start, mhi2_trampoline_end
    .global mhi2_trampoline_callback, mhi2_trampoline_resume
    .hidden mhi2_trampoline_start, mhi2_trampoline_end
    .hidden mhi2_trampoline_callback, mhi2_trampoline_resume
mhi2_trampoline_start:
    push {r0-r3, r12, lr}
    mrs r0, cpsr
    vmrs r1, fpscr
    push {r0, r1}
    vpush {d0-d7}
    vpush {d16-d31}
    mov r0, r8
    mov r1, r5
    ldr r12, mhi2_trampoline_callback
    blx r12
    vpop {d16-d31}
    vpop {d0-d7}
    pop {r0, r1}
    vmsr fpscr, r1
    msr APSR_nzcvqg, r0
    pop {r0-r3, r12, lr}
    ldr r4, [r8, #0x24]
    mov r2, r4
    ldr pc, mhi2_trampoline_resume
mhi2_trampoline_callback:
    .word 0
mhi2_trampoline_resume:
    .word 0
mhi2_trampoline_end:
    .section .note.GNU-stack,"",%progbits
