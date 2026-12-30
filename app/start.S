/* SPDX-License-Identifier: GPL-2.0-only
 * Entered from the boot loader's "go", MMU and caches off: our own stack, zeroed data, then main(). */
    .section .text.start
    .global _start
_start:
    /* what the boot loader needs back when we return to it (it keeps its own data's address in x18). Kept in .data:
     * the zeroing below leaves it alone */
    ldr x9, =entry_regs
    stp x18, x19, [x9, #0]
    stp x20, x21, [x9, #16]
    stp x22, x23, [x9, #32]
    stp x24, x25, [x9, #48]
    stp x26, x27, [x9, #64]
    stp x28, x29, [x9, #80]
    mov x10, sp
    stp x30, x10, [x9, #96]
    mrs x10, CurrentEL
    cmp x10, #8
    b.ne 4f
    mrs x10, vbar_el2
    mrs x11, sctlr_el2
    stp x10, x11, [x9, #112]
    mrs x10, ttbr0_el2
    mrs x11, tcr_el2
    stp x10, x11, [x9, #128]
    mrs x10, mair_el2
    str x10, [x9, #144]
4:
    ldr x0, =__stack_top
    mov sp, x0
    ldr x2, =__bss_start
    ldr x3, =__bss_end
1:  cmp x2, x3
    b.hs 2f
    str xzr, [x2], #8
    b 1b
2:  bl main
    /* main() returns to start an app: give the machine back to the boot loader as it gave it to us. The caches are
     * cleaned by set and way with no access to memory in between */
    mrs x10, CurrentEL
    cmp x10, #8
    b.ne 3f
    ldr x9, =entry_regs
    ldp x10, x11, [x9, #112]
    dsb sy
    msr sctlr_el2, x11              /* MMU and caches as found */
    isb
    dmb sy
    mrs x0, clidr_el1
    and w3, w0, #0x07000000
    lsr w3, w3, #23                 /* twice the level of coherency */
    cbz w3, 9f
    mov w10, #0                     /* twice the level */
5:  add w2, w10, w10, lsr #1
    lsr w1, w0, w2
    and w1, w1, #7
    cmp w1, #2                      /* a data cache? */
    b.lt 8f
    msr csselr_el1, x10
    isb
    mrs x1, ccsidr_el1
    and w2, w1, #7
    add w2, w2, #4                  /* log2 of the line */
    ubfx w4, w1, #3, #10            /* ways - 1 */
    clz w5, w4
    ubfx w6, w1, #13, #15           /* sets - 1 */
6:  mov w7, w4
7:  lsl w8, w7, w5
    orr w11, w10, w8
    lsl w8, w6, w2
    orr w11, w11, w8
    dc cisw, x11
    subs w7, w7, #1
    b.ge 7b
    subs w6, w6, #1
    b.ge 6b
8:  add w10, w10, #2
    cmp w3, w10
    b.gt 5b
9:  dsb sy
    msr csselr_el1, xzr
    ldr x9, =entry_regs
    ldp x10, x11, [x9, #128]
    msr ttbr0_el2, x10
    msr tcr_el2, x11
    ldr x10, [x9, #144]
    msr mair_el2, x10
    ldr x10, [x9, #112]
    msr vbar_el2, x10
    tlbi alle2
    ic iallu
    dsb sy
    isb
    ldp x18, x19, [x9, #0]
    ldp x20, x21, [x9, #16]
    ldp x22, x23, [x9, #32]
    ldp x24, x25, [x9, #48]
    ldp x26, x27, [x9, #64]
    ldp x28, x29, [x9, #80]
    ldp x30, x10, [x9, #96]
    mov sp, x10
    mov x0, #0
    ret
3:  wfe
    b 3b

    .section .data
    .balign 16
entry_regs:
    .skip 160
    .text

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
