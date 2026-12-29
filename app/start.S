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

/* any exception at all goes to fault(), which says so on the screen */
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
    ldr x0, =__stack_top
    mov sp, x0
    mrs x3, CurrentEL
    cmp x3, #8
    b.eq 1f
    mrs x0, esr_el1
    mrs x1, elr_el1
    mrs x2, far_el1
    b fault
1:  mrs x0, esr_el2
    mrs x1, elr_el2
    mrs x2, far_el2
    b fault
