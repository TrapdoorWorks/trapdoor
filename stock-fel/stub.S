/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The program that takes BL31's place at 0x48000000 when the boot chain is pushed over FEL, entered at EL3. It comes from
 * THEA1200Modding's docs/mainline/uboot/pkg-monitor-stub.S; the path used here is "stock_chainload", taken when RTC
 * register 0x07000114 holds 0x4b4f5453: it puts stock's U-Boot and monitor in place, does what stock boot0 would have done
 * and enters the monitor. The rest of the file is the NAND boot package's path, not used here.
 * Built by build.sh, which gives BL31_FILE 1 KB of zeros. */
	/* a letter on the serial port (UART0), for where a start of stock stopped; x13 and x14 are free here */
	.macro	mark c
	mov	x13, #0x05000000
	mov	w14, #\c
	str	w14, [x13]
	.endm

	.text
	.global _start
_start:
	/* stock boot0 leaves the DMA bus clock gated and the controller in reset; BL31's security setup writes a DMA register and
	 * would stall the bus. H6 CCU DMA_BGR_REG (0x0300170c): bit 0 clock gate, bit 16 reset de-assert */
	mov	x6, #0x1000
	movk	x6, #0x0300, lsl #16
	ldr	w7, [x6, #0x70c]
	orr	w7, w7, #0x10000
	orr	w7, w7, #1
	str	w7, [x6, #0x70c]
	dsb	sy
	/* dual boot: if thea-loader (or a test) left our "go stock" marker in RTC register 0x07000114, clear it
	 * and jump straight to stock_chainload instead of running our own BL31/U-Boot at all */
	mov	x6, #0x0114
	movk	x6, #0x0700, lsl #16		/* 0x07000114 */
	ldr	w7, [x6]
	mov	w8, #0x5453
	movk	w8, #0x4b4f, lsl #16		/* 0x4b4f5453, memory bytes "STOK" */
	cmp	w7, w8
	b.ne	10f
	mov	w7, #0
	str	w7, [x6]
	dsb	sy
	b	stock_chainload
10:
	/* after a shutdown or a reboot (Linux left 0x54484F46 or 0x54484541 in this RTC register) light the green power LED again at once: the reset put it
	 * out, and it should stay on until the loader is ready for the button (thea_leds.h, which also erases the note) */
	mov	x6, #0x011c
	movk	x6, #0x0700, lsl #16
	ldr	w7, [x6]
	mov	w8, #0x4f46
	movk	w8, #0x5448, lsl #16
	cmp	w7, w8
	b.eq	8f
	mov	w8, #0x4541
	movk	w8, #0x5448, lsl #16
	cmp	w7, w8
	b.ne	9f
8:
	mov	x6, #0x2000
	movk	x6, #0x0702, lsl #16		/* R_PIO port L */
	mov	w7, #0x7777
	movk	w7, #0x1171, lsl #16		/* PL4, PL6, PL7 outputs */
	str	w7, [x6]
	mov	w7, #0x10
	str	w7, [x6, #0x10]			/* PL4, the power LED */
	dsb	sy
9:
	/* boot0 starts the arisc helper processor (R_CPUCFG bit 0) even though our scp item is empty: stop it before BL31 starts the other cores */
	mov	x6, #0x0400
	movk	x6, #0x0700, lsl #16		/* 0x07000400 */
	ldr	w7, [x6]
	bic	w7, w7, #1
	str	w7, [x6]
	dsb	sy
	/* boot0 leaves its own data in SRAM A1 (page-table-like descriptors at 0x25000 and up). BL31 keeps its PSCI bakery locks and
	 * topology there and does not clear that part, so the other cores spin forever on a lock that looks held: zero BL31's data area */
	mov	x0, #0x1000
	movk	x0, #0x2, lsl #16		/* 0x21000 */
	mov	x2, #0x8000
	movk	x2, #0x2, lsl #16		/* 0x28000 */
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

/* Dual boot, stock side: boot0 already loaded and poked our own u-boot item at 0x4a000000 (flags at
 * +0x4e9, +0x4f8 and +0x500..+0x50c, values/meaning not decoded). Rather than guess them, save what is
 * already there and transplant it onto the same offsets of the stock u-boot image once it has overwritten
 * that region: whatever boot0 wrote, it wrote without knowing or caring which u-boot binary is present.
 *
 * The stock u-boot and monitor (BL31) images are NOT embedded in this item: this item's NAND package slot
 * has only ~41 KB of slack before it runs into the 'scp' item, nowhere near enough for the ~800 KB stock
 * u-boot blob. For now they are expected already staged in RAM by the caller (FEL push, for bring-up
 * testing) at the fixed addresses below. The eventual NAND path needs its own place to keep them (e.g. the
 * DATA partition, read by our own NAND driver before this runs) -- not solved yet. */
stock_chainload:
	mark	'D'
	mov	x6, #0x0400
	movk	x6, #0x0700, lsl #16		/* 0x07000400: stop arisc, same as the normal path */
	ldr	w7, [x6]
	bic	w7, w7, #1
	str	w7, [x6]
	dsb	sy

	mov	x0, #0x0000
	movk	x0, #0x4a00, lsl #16		/* 0x4a000000: u-boot load address, boot0 already poked it */
	add	x1, x0, #0x4e8			/* 8-byte aligned window covering +0x4e9 */
	ldr	x9, [x1]
	add	x1, x0, #0x4f8			/* covers +0x4f8 */
	ldr	x10, [x1]
	add	x1, x0, #0x500			/* covers +0x500..+0x50c */
	ldp	x11, x12, [x1]

	mov	x1, #0x0000
	movk	x1, #0x5000, lsl #16		/* 0x50000000: FEL-staged stock u-boot item */
	mov	x2, #0xc0000			/* stock u-boot item size, exact */
3:	ldp	x3, x4, [x1], #16
	stp	x3, x4, [x0], #16
	subs	x2, x2, #16
	b.hi	3b
	dsb	sy

	mov	x0, #0x0000
	movk	x0, #0x4a00, lsl #16
	add	x1, x0, #0x4e8
	str	x9, [x1]
	add	x1, x0, #0x4f8
	str	x10, [x1]
	add	x1, x0, #0x500
	stp	x11, x12, [x1]
	dsb	sy

	/* Stock's monitor (BL31) must run IN PLACE at 0x48000000 (its own build's base), not be relocated to
	 * SRAM A2 like ours: it is a prebuilt vendor blob using PC-relative (adrp) addressing for its own
	 * internal references, so loading it anywhere else silently corrupts those (found the hard way: over
	 * FEL it ran only as far as its first console print and no further, no other symptom, until loaded at
	 * its real address instead). But this stub is ITSELF running from 0x48000000 right now, and stock's
	 * monitor (bigger than this whole stub) would overwrite the very code performing the copy, mid-loop.
	 * So relocate the copy-and-jump step to SRAM A2 (0x104000) first -- unused on this path, since stock's
	 * own monitor replaces our BL31 entirely here -- and run it from there, safely out of the way of what
	 * it is about to overwrite. */
	adr	x1, stock_trampoline
	/* not 0x104000 here: the helper processor's firmware goes over that */
	mov	x0, #0x4000
	movk	x0, #0x2, lsl #16		/* 0x24000, SRAM A1 */
	mov	x5, x0
	ldr	w2, stock_trampoline_size
4:	ldp	x3, x4, [x1], #16
	stp	x3, x4, [x0], #16
	subs	x2, x2, #16
	b.hi	4b
	dsb	sy
	ic	iallu
	dsb	sy
	isb
	br	x5

	.balign 8
stock_trampoline_size:
	.word	((stock_trampoline_end - stock_trampoline) + 15) & ~15
	.balign 16
stock_trampoline:
	mov	x0, #0x0000
	movk	x0, #0x4800, lsl #16		/* 0x48000000: stock monitor's real, fixed load/run address */
	mov	x1, #0x0000
	movk	x1, #0x5010, lsl #16		/* 0x50100000: staged stock monitor (BL31) item */
	mov	x5, x0
	mov	x2, #0xc2e0			/* stock monitor size (0xc2dc), rounded up to 16 */
6:	ldp	x3, x4, [x1], #16
	stp	x3, x4, [x0], #16
	subs	x2, x2, #16
	b.hi	6b
	mark	'E'
	/* clocks stock boot0 switches on (boot0.bin 0x4198, 0x4210..0x4286), the graphics PLL among them */
	movz	x6, #0x701, lsl #16
	movk	x6, #0x244
	ldr	w7, [x6]
	movz	x8, #0xa700, lsl #16
	movk	x8, #0x0
	orr	w7, w7, w8
	str	w7, [x6]
	dsb	sy
	orr	w7, w7, #0x60000
	str	w7, [x6]
	dsb	sy
	movz	x6, #0x300, lsl #16
	movk	x6, #0x17bc
	mov	w7, #1
	str	w7, [x6]
	dsb	sy
	movz	x6, #0x30f, lsl #16
	movk	x6, #0x40
	mov	w7, #1
	str	w7, [x6]
	dsb	sy
	movz	x6, #0x300, lsl #16
	movk	x6, #0x1028
	ldr	w7, [x6]
	orr	w7, w7, #0x80000000
	str	w7, [x6]
	dsb	sy
	movz	x9, #0x10, lsl #16
20:	subs	x9, x9, #1
	b.ne	20b
	movz	x6, #0x300, lsl #16
	movk	x6, #0x1030
	ldr	w7, [x6]
	orr	w7, w7, #0x80000000
	str	w7, [x6]
	dsb	sy
	movz	x9, #0x10, lsl #16
21:	subs	x9, x9, #1
	b.ne	21b
	movz	x6, #0x300, lsl #16
	movk	x6, #0x1040
	ldr	w7, [x6]
	orr	w7, w7, #0x80000000
	str	w7, [x6]
	dsb	sy
	movz	x9, #0x10, lsl #16
22:	subs	x9, x9, #1
	b.ne	22b
	movz	x6, #0x300, lsl #16
	movk	x6, #0x1048
	ldr	w7, [x6]
	orr	w7, w7, #0x80000000
	str	w7, [x6]
	dsb	sy
	movz	x9, #0x10, lsl #16
23:	subs	x9, x9, #1
	b.ne	23b
	movz	x6, #0x300, lsl #16
	movk	x6, #0x1058
	ldr	w7, [x6]
	orr	w7, w7, #0x80000000
	str	w7, [x6]
	dsb	sy
	movz	x9, #0x10, lsl #16
24:	subs	x9, x9, #1
	b.ne	24b
	movz	x6, #0x300, lsl #16
	movk	x6, #0x1060
	ldr	w7, [x6]
	orr	w7, w7, #0x80000000
	str	w7, [x6]
	dsb	sy
	movz	x9, #0x10, lsl #16
25:	subs	x9, x9, #1
	b.ne	25b
	movz	x6, #0x300, lsl #16
	movk	x6, #0x1078
	ldr	w7, [x6]
	orr	w7, w7, #0x80000000
	str	w7, [x6]
	dsb	sy
	movz	x9, #0x10, lsl #16
26:	subs	x9, x9, #1
	b.ne	26b
	mark	'F'
	/* the helper processor, as stock boot0 does it: its firmware (staged at 0x50200000) into SRAM A2, then out of reset.
	 * Its DRAM part is written to 0x48100000 by the caller */
	mov	x0, #0x0000
	movk	x0, #0x10, lsl #16		/* 0x100000 */
	mov	x1, #0x0000
	movk	x1, #0x5020, lsl #16		/* 0x50200000 */
	mov	x2, #0x18000
7:	ldp	x3, x4, [x1], #16
	stp	x3, x4, [x0], #16
	subs	x2, x2, #16
	b.hi	7b
	dsb	sy
	mov	x6, #0x0400
	movk	x6, #0x0700, lsl #16		/* 0x07000400 */
	ldr	w7, [x6]
	bic	w7, w7, #1
	str	w7, [x6]
	dsb	sy
	orr	w7, w7, #1
	str	w7, [x6]
	dsb	sy
	dsb	sy
	mark	'G'
	ic	iallu
	dsb	sy
	isb
	br	x5
stock_trampoline_end:
