# What it takes to boot stock

Written 2026-12-29 from the notes and history in THEA1200Modding and trapdoor-linux, and that day's serial logs.

## Stock's own chain

| Step | What | Where |
|---|---|---|
| boot ROM | loads boot0, or waits in FEL | |
| boot0 | sets up DRAM (924 MHz), loads the boot package, starts the helper processor | blocks 0-7, several copies |
| boot package | U-Boot (32-bit, 2014.07), BL31, SCP firmware, device trees | blocks 8-57, five copies |
| U-Boot | waits for the power button, reads `boot`, `boota` | |
| BL31 | switches to 64-bit and enters the kernel | |
| kernel | Linux 3.10.65 and its ramdisk, then `rootfs` | stock's FTL area |

The power button wait is skipped when RTC register `0x07000108` has low nibble `f`.

## Proven

- A changed stock boot package boots from the NAND, from power-on (2026-12-26: standby light, then a double tap).
- Patched stock U-Boot can tell one tap from two, and can run different commands for each.
- Stock U-Boot cannot read the USB stick: it drives only the EHCI port that no socket is wired to.
- `boota` starting a 64-bit image through BL31 is what every stock boot does.
- Over FEL, our boot loader and a stub can start stock completely, to its login prompt (2026-12-29).

## Traps

- **Writing behind stock's FTL** (anything from `reserved` on, `boot` included) can stop stock booting, and stock's U-Boot
  then erases blocks by itself (2026-12-21). The likely cause, not tested, is that the writer then left out the second
  error-correction codeword of each page.
- **Stock U-Boot started without stock boot0 rewrites boot0** in the NAND (2026-12-21 and again 2026-12-29).

## Starting stock over FEL: what stands in for boot0

Read from stock boot0's code and confirmed on the machine, 2026-12-29. U-Boot goes to `0x4a000000`, the monitor to
`0x48000000`, entered at EL3, and:

| What | Without it |
|---|---|
| dtb at `0x4a200000`, `soc-cfg` item at `0x4a300000` | U-Boot hangs after `I2C:` |
| byte `0x4a0004e9` = 1 (monitor present) | the 64-bit kernel is entered in 32-bit mode: data abort |
| SCP: first `0x18000` bytes to SRAM `0x100000`, the next `0x4000` to `0x48100000`, boot0 header bytes `0x38..0xb8` over `0x104008`, then bit 0 of `0x07000400` cleared and set | hang at `sunxi-arisc driver begin startup` |
| boot0's clock writes: `0x07010244` \|= `0xa7000000`, then `0x60000`; `0x030017bc` = 1; `0x030f0040` = 1; bit 31 of `0x03001028`, `030`, `040`, `048`, `058`, `060`, `078` | hang in `rcS`, while drivers load |

Stock U-Boot also needs its boot0 rewrite (file offset `0x9010`) patched out. Still wrong: stock's shutdown is a restart,
and the restart stalls after a FEL start, so the machine needs its power pulled.

trapdoor itself runs at EL2, so it cannot enter stock's monitor alone. Our BL31 has one call for that
(`boot/tf-a/new`), and "The A1200" in the menu uses it:

1. Stock's flash layer is read: the partition table, and an Android boot image at the start of `boot`. Without them
   nothing is started, because stock's U-Boot erases blocks by itself on a NAND it does not understand.
2. U-Boot, monitor, device tree, `soc-cfg` and SCP come out of the first boot package copy that is whole and is stock's,
   and the DRAM parameters out of boot0. Both carry checksums. The patches are those of `stock-fel/prepare.py`.
3. USB and NAND controller go back into reset (the display keeps sending a black picture, so the monitor stays awake), the CPU to the clock the boot loader left, the pieces and
   `stub.S` to their places, and BL31 is asked to enter the stub at EL3.

On the PC the extraction gives, byte for byte, the files that started stock over FEL (`test/stock_items.sh`). On the
machine, started over FEL, it brought stock 1.0.5 up to its login prompt on 2026-12-29. The serial port shows `A`..`G`
on the way; stock's monitor follows.

The first try hung at the handover. BL31's new code also cleared the EL2 and EL1 TLBs from EL3 with `SCR_EL3.NS` = 0;
with those two instructions gone it works. Why they hung is not established (QEMU lets them through).

## The other way round (recommended)

Leave stock's chain as it is and start trapdoor from stock's U-Boot, which `boota`s trapdoor wrapped as an Android boot
image. What makes it choose trapdoor over stock at power-on is not decided (a double tap was turned down).

trapdoor is about 90 KB. Appended to the U-Boot item of the boot package, boot0 loads it into memory itself: no NAND
driver, no FTL write, no helper processor or boot0 work.

Not yet shown: that `boota` starts our program this way, that the screen address can be read after stock's display
setup, and that our USB driver starts in that state.
