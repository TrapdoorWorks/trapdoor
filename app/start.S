/* SPDX-License-Identifier: GPL-2.0-only
 * Entered from the boot loader's "go", MMU and caches off: our own stack, zeroed data, then main(). */
    .section .text.start
    .global _start
_start:
    ldr x0, =__stack_top
    mov sp, x0
    ldr x2, =__bss_start
    ldr x3, =__bss_end
1:  cmp x2, x3
    b.hs 2f
    str xzr, [x2], #8
    b 1b
2:  bl main
3:  wfe
    b 3b

/* any exception at all: every register is kept in fault_regs (x0..x30, then sp) and fault() runs on a stack of its
 * own. When it returns, the interrupted program goes on from the address fault() has set. */
    .macro vector
    .balign 128
    b fault_entry
    .endm
    .balign 2048
    .global vectors
vectors:
    .rept 16
    vector
    .endr

fault_entry:
    msr tpidr_el0, x0
    ldr x0, =fault_regs
    stp x1, x2, [x0, #8]
    stp x3, x4, [x0, #24]
    stp x5, x6, [x0, #40]
    stp x7, x8, [x0, #56]
    stp x9, x10, [x0, #72]
    stp x11, x12, [x0, #88]
    stp x13, x14, [x0, #104]
    stp x15, x16, [x0, #120]
    stp x17, x18, [x0, #136]
    stp x19, x20, [x0, #152]
    stp x21, x22, [x0, #168]
    stp x23, x24, [x0, #184]
    stp x25, x26, [x0, #200]
    stp x27, x28, [x0, #216]
    stp x29, x30, [x0, #232]
    mrs x1, tpidr_el0
    str x1, [x0]
    mov x1, sp
    str x1, [x0, #248]
    ldr x2, =__stack_top
    cmp x1, x2
    b.ls 1f
    sub x1, x1, #256            /* already on the fault stack: go on below what is there */
    and x1, x1, #~15
    b 2f
1:  ldr x1, =__fault_stack_top
2:  mov sp, x1
    bl fault
    ldr x0, =fault_regs
    ldr x1, [x0, #248]
    mov sp, x1
    ldp x2, x3, [x0, #16]
    ldp x4, x5, [x0, #32]
    ldp x6, x7, [x0, #48]
    ldp x8, x9, [x0, #64]
    ldp x10, x11, [x0, #80]
    ldp x12, x13, [x0, #96]
    ldp x14, x15, [x0, #112]
    ldp x16, x17, [x0, #128]
    ldp x18, x19, [x0, #144]
    ldp x20, x21, [x0, #160]
    ldp x22, x23, [x0, #176]
    ldp x24, x25, [x0, #192]
    ldp x26, x27, [x0, #208]
    ldp x28, x29, [x0, #224]
    ldr x30, [x0, #240]
    ldr x1, [x0, #8]
    ldr x0, [x0]
    eret
