/*
 * Copyright (c) 2026, the trapdoor authors
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * The one call trapdoor needs from EL2: leave this monitor and enter the program it has put at 0x48000000 the way stock
 * boot0 enters stock's monitor, at EL3 with MMU and caches off (stock-fel/stub.S). It does not come back.
 */
#include <common/debug.h>
#include <common/runtime_svc.h>
#include <drivers/console.h>

#include <sunxi_private.h>

#define THEA_SMC_PROBE		0xc2005400U	/* answers THEA_SMC_HERE */
#define THEA_SMC_STOCK		0xc2005401U
#define THEA_SMC_HERE		0x54484541U

void __dead2 thea_leave(uintptr_t to);
void thea_blink_stop(void);

static uintptr_t thea_smc_handler(uint32_t smc_fid, u_register_t x1, u_register_t x2, u_register_t x3,
				  u_register_t x4, void *cookie, void *handle, u_register_t flags)
{
	switch (smc_fid) {
	case THEA_SMC_PROBE:
		SMC_RET1(handle, THEA_SMC_HERE);
	case THEA_SMC_STOCK:
		console_switch_state(CONSOLE_FLAG_BOOT);	/* BL31 is quiet once it has booted */
		NOTICE("BL31: leaving for stock\n");
		console_flush();
		/* what comes next overwrites this monitor: no core may be running in it */
		thea_blink_stop();
		sunxi_cpu_power_off_others();
		thea_leave(0x48000000UL);
	default:
		SMC_RET1(handle, SMC_UNK);
	}
}

DECLARE_RT_SVC(thea_stock, OEN_SIP_START, OEN_SIP_END, SMC_TYPE_FAST, NULL, thea_smc_handler);
