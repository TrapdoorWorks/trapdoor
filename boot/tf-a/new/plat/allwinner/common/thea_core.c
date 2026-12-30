/*
 * Copyright (c) 2026, the trapdoor authors
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Core 3 flashes the floppy light while the machine starts (thea_blink.S). It is started here, behind PSCI's back, and
 * given up as soon as a system asks for it, or stock is started.
 */
#include <arch_helpers.h>
#include <drivers/delay_timer.h>
#include <lib/mmio.h>

#include <sunxi_cpucfg.h>
#include <sunxi_mmap.h>
#include <sunxi_private.h>

#define BLINK_CORE	3
#define BLINK_MODE	0x0700010cU
#define NOTE		0x0700011cU
#define NOTE_EXIT	0x54484541U	/* an app exited or restarted: nothing to wait for */
#define NOTE_AMIGA	0x5448454dU

void thea_blink(void);
void thea_blink_start(void);
void thea_blink_stop(void);

static int blinking;

void thea_blink_start(void)
{
	uintptr_t lo = SUNXI_CPUCFG_RVBAR_LO_REG(BLINK_CORE), hi = SUNXI_CPUCFG_RVBAR_HI_REG(BLINK_CORE);
	uint32_t was_lo = mmio_read_32(lo), was_hi = mmio_read_32(hi), note = mmio_read_32(NOTE);

	mmio_write_32(BLINK_MODE, (note == NOTE_EXIT || note == NOTE_AMIGA) ? 0 : 1);
	mmio_write_32(lo, (uint32_t)(uintptr_t)thea_blink);
	mmio_write_32(hi, 0);
	dsb();
	sunxi_cpu_on(BLINK_CORE);
	mdelay(1);		/* it has taken its start address: put PSCI's back */
	mmio_write_32(lo, was_lo);
	mmio_write_32(hi, was_hi);
	blinking = 1;
}

void thea_blink_stop(void)
{
	if (!blinking)
		return;
	blinking = 0;
	mmio_write_32(BLINK_MODE, 0xff);
	mdelay(10);		/* it looks every 4 ms, then sleeps: safe to reset */
}
