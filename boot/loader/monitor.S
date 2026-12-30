/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The front of the boot package's 'monitor' item. Stock boot0 loads that item to 0x48000000 and warm-resets into
 * AArch64 there, MMU and caches off. Our BL31 is linked for SRAM A2 (0x104000): this copies it there and jumps.
 * The first code of ours at power-on, so it lights the floppy light at once: the first beat of the slow flash that goes
 * on (boot/u-boot/new/cmd/thea_flash.c, then trapdoor) until the power button counts. After an app has exited nobody
 * is asked to press it, and the power light comes on instead.
 * From THEA1200Modding's pkg-monitor-stub.S, without its trials of starting stock: BL31 does that itself here.
 */
	.text
	.global _start
_start:
	/* R_PIO port L: PL4 (power), PL6 (hard drive, dark) and PL7 (floppy) outputs; the note an app left in the RTC decides which is lit */
	mov	x6, #0x2000
	movk	x6, #0x0702, lsl #16		/* 0x07022000 */
	ldr	w7, [x6]
	mov	w9, #0xffff
	movk	w9, #0x00f0, lsl #16	/* the three pins' own bits */
	and	w7, w7, w9
	orr	w7, w7, #0x00010000
	orr	w7, w7, #0x01000000
	orr	w7, w7, #0x10000000
	str	w7, [x6]
	mov	x8, #0x011c
	movk	x8, #0x0700, lsl #16		/* 0x0700011c */
	ldr	w8, [x8]
	mov	w9, #0x4541
	movk	w9, #0x5448, lsl #16		/* exit or reboot */
	cmp	w8, w9
	mov	w9, #0x454d
	movk	w9, #0x5448, lsl #16		/* restart from Bare Metal */
	ccmp	w8, w9, #4, ne
	mov	w9, #0x80			/* floppy */
	mov	w10, #0x10			/* power */
	csel	w9, w10, w9, eq
	ldr	w7, [x6, #0x10]
	mov	w11, #0xd0
	bic	w7, w7, w11
	orr	w7, w7, w9
	str	w7, [x6, #0x10]
	/* when the light came on: the flashing that follows counts its beats from here, so that it goes on unbroken */
	mrs	x12, cntpct_el0
	mov	x8, #0x0110
	movk	x8, #0x0700, lsl #16		/* 0x07000110 */
	str	w12, [x8]
	/* boot0 leaves the DMA controller gated and in reset, and BL31 writing one of its registers would stall the bus:
	 * DMA_BGR_REG (0x0300170c), clock on and reset off */
	mov	x6, #0x1000
	movk	x6, #0x0300, lsl #16
	ldr	w7, [x6, #0x70c]
	orr	w7, w7, #0x10000
	orr	w7, w7, #1
	str	w7, [x6, #0x70c]
	dsb	sy
	/* boot0 starts the helper processor even with an empty scp item: stop it before BL31 starts the other cores */
	mov	x6, #0x0400
	movk	x6, #0x0700, lsl #16		/* 0x07000400 */
	ldr	w7, [x6]
	bic	w7, w7, #1
	str	w7, [x6]
	dsb	sy
	/* boot0 leaves its own data in SRAM A1, where BL31 keeps locks it does not clear: zero 0x21000 to 0x28000 */
	mov	x0, #0x1000
	movk	x0, #0x2, lsl #16
	mov	x2, #0x8000
	movk	x2, #0x2, lsl #16
2:	stp	xzr, xzr, [x0], #16
	cmp	x0, x2
	b.lo	2b
	dsb	sy
	adr	x1, payload
	mov	x0, #0x4000
	movk	x0, #0x10, lsl #16		/* 0x104000 */
	mov	x5, x0
	ldr	w2, size
1:	ldp	x3, x4, [x1], #16
	stp	x3, x4, [x0], #16
	subs	x2, x2, #16
	b.hi	1b
	dsb	sy
	ic	iallu
	dsb	sy
	isb
	br	x5
	.balign 8
size:	.word	((payload_end - payload) + 15) & ~15
	.balign 64
payload:
	.incbin	BL31_FILE
payload_end:
	.balign 16
