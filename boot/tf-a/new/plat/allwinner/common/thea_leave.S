/*
 * Copyright (c) 2026, the trapdoor authors
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <arch.h>
#include <asm_macros.S>

	.globl	thea_leave

	/* a letter on the serial port, for where the handover stopped: A..C here, D.. in stock-fel/stub.S */
	.macro	mark c
	mov_imm	x10, 0x05000000
	mov	w11, #\c
	str	w11, [x10]
	.endm

/* void thea_leave(uintptr_t to): EL2 and EL3 as near to reset as matters to what comes next, then jump. No stack. */
func thea_leave
	mov	x19, x0
	msr	daifset, #0xf
	ldr	x1, =0x30c50830		/* SCTLR_EL2 with its MMU and caches off */
	msr	sctlr_el2, x1
	msr	hcr_el2, xzr
	msr	cptr_el3, xzr
	msr	mdcr_el3, xzr
	isb
	bl	disable_mmu_icache_el3
	mark	'A'
	mov	x0, #DCCISW
	bl	dcsw_op_all
	mark	'B'
	msr	scr_el3, xzr
	ic	iallu
	tlbi	alle3
	dsb	sy
	isb
	mark	'C'
	br	x19
endfunc thea_leave
