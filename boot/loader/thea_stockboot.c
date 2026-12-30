// SPDX-License-Identifier: GPL-2.0-only
/*
 * thea_stockboot: run the program that starts stock (boot/stockboot), which this boot loader carries so that the
 * machine needs no stick. Added by boot/build.sh to the loader for the NAND only.
 */
#include <command.h>
#include <cpu_func.h>
#include <linux/string.h>

extern const u8 stockboot_start[], stockboot_end[];
asm(".section .rodata\n.balign 8\n.global stockboot_start\n.global stockboot_end\n"
    "stockboot_start:\n.incbin \"cmd/stockboot.bin\"\nstockboot_end:\n.previous\n");

#define STOCKBOOT_AT	0x45000000UL

static int do_thea_stockboot(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	ulong size = stockboot_end - stockboot_start;

	memcpy((void *)STOCKBOOT_AT, stockboot_start, size);
	flush_dcache_range(STOCKBOOT_AT, ALIGN(STOCKBOOT_AT + size, 64));
	dcache_disable();
	icache_disable();
	invalidate_icache_all();
	((void (*)(void))STOCKBOOT_AT)();
	return CMD_RET_FAILURE;
}

U_BOOT_CMD(thea_stockboot, 1, 0, do_thea_stockboot, "start stock from the NAND, after the power button", "");
