// SPDX-License-Identifier: GPL-2.0-only
/*
 * The floppy light flashes slowly while the machine starts, and is solid only when a press of the power button counts.
 * A core of its own does the flashing (tf-a/new/plat/allwinner/common/thea_blink.S); this only says what is wanted:
 * a second on, a second off from the boot loader on the NAND, half as long from the stick's U-Boot (the build with the
 * screen) and trapdoor. After an app has exited nothing is waited for: the power light instead.
 */
#include <command.h>
#include <asm/io.h>

#define RPIO_CFG0	0x07022000UL
#define RPIO_DAT	0x07022010UL
#define PL_POWER	(1u << 4)
#define PL_HDD		(1u << 6)
#define PL_FLOPPY	(1u << 7)
#define THEA_NOTE	0x0700011CUL
#define THEA_BLINK	0x0700010CUL
#define NOTE_EXIT	0x54484541u
#define NOTE_AMIGA	0x5448454Du

#ifdef THEA_ALWAYS_SCREEN
#define BEATS_A_SECOND	2
#else
#define BEATS_A_SECOND	1
#endif

void thea_flash_on(void)
{
	u32 note = readl(THEA_NOTE);

	clrsetbits_le32(RPIO_CFG0, (0xfu << 16) | (0xfu << 24) | (0xfu << 28), (1u << 16) | (1u << 24) | (1u << 28));
	clrbits_le32(RPIO_DAT, PL_HDD);
	if (note == NOTE_EXIT || note == NOTE_AMIGA) {
		writel(0, THEA_BLINK);
		clrsetbits_le32(RPIO_DAT, PL_FLOPPY, PL_POWER);
		return;
	}
	/* lit, so that under a boot loader with no core for this it is at least on */
	clrsetbits_le32(RPIO_DAT, PL_POWER, PL_FLOPPY);
	writel(BEATS_A_SECOND, THEA_BLINK);
}

static int do_thea_flash(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	thea_flash_on();
	return 0;
}

U_BOOT_CMD(thea_flash, 1, 0, do_thea_flash, "flash the floppy light while starting", "");
