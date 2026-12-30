/*
 * Copyright (c) 2026, the trapdoor authors
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * The floppy light's flashing, on a processor core of its own (core 3), so that it keeps time whatever the others are
 * busy loading. It runs at EL3 with MMU off and no stack, and uses nothing but the RTC register that says what is wanted:
 *   0      leave the light to whoever else drives it
 *   1, 2   flash, one or two beats a second
 *   0xff   stop for good: the core is about to be taken for something else
 * The beat is counted from when the first stage lit the light (boot/loader/monitor.S). The pin is written only when it
 * is wrong, as others write the same register.
 * test/blink.sh builds this file with the addresses in ordinary memory.
 */
#ifndef BLINK_DATA
#define BLINK_DATA	0x07022010	/* R_PIO port L; PL7 is the floppy light */
#define BLINK_MODE	0x0700010c
#define BLINK_LIT	0x07000110	/* the counter, low half, when the light came on */
#endif
#ifndef BLINK_HZ
#define BLINK_HZ	24000000	/* the generic timer's: CNTFRQ is not set on a core just reset */
#endif

	.section .text.thea_blink, "ax"
	.global	thea_blink
	.type	thea_blink, %function
	.balign	8
thea_blink:
	ldr	x1, =BLINK_DATA
	ldr	x2, =BLINK_MODE
	ldr	x3, =BLINK_LIT
	ldr	x4, =BLINK_HZ
1:	ldr	w5, [x2]
	cmp	w5, #0xff
	b.eq	9f
	sub	w6, w5, #1
	cmp	w6, #1
	b.hi	4f
	udiv	x7, x4, x5		/* counts to a beat's half */
	mrs	x8, cntpct_el0
	ldr	w9, [x3]
	sub	x8, x8, x9
	udiv	x8, x8, x7
	ldr	w9, [x1]
	and	w10, w9, #0xffffff7f
	tbnz	x8, #0, 2f
	orr	w10, w10, #0x80
2:	cmp	w9, w10
	b.eq	4f
	str	w10, [x1]
	/* look again in 4 ms */
4:	mrs	x8, cntpct_el0
	add	x8, x8, x4, lsr #8
5:	mrs	x9, cntpct_el0
	cmp	x9, x8
	b.lo	5b
	b	1b
9:	dsb	sy
	wfi
	b	9b
	.ltorg
	.size	thea_blink, . - thea_blink
