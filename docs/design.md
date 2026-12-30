# trapdoor: design note

Written 2026-12-29. A design, not yet built. "Proven" means seen on one machine or over FEL, as stated; everything else
is a plan or a guess.

## What it is

A new solution for THE A1200 (Allwinner H6, 512 MB RAM, 512 MB NAND) that starts straight from the boot loader, with
no Linux underneath:

1. an installer with its own on-screen UI,
2. which backs the machine up,
3. extracts the owner's files, including stock's kernel and ramdisk,
4. and installs trapdoor on the NAND.

**Stock must still boot afterwards.**

## Sources

| Repository | What comes from it |
|---|---|
| `BareMetal1200` | screen drawing, USB, FAT32/exFAT, the bare metal Amiga |
| `trapdoor-linux` | boot chain, NAND code, backup and restore logic, the owner-facing steps |
| `THEA1200Modding`, `booter`, `the1200-force-fel` | background only |

## Rules

- No backup, no write. The backup is on the stick and checked first.
- FEL stays the way back. Nothing here may depend on the NAND being good.
- Stock's `rootfs` and user area are not rewritten.
- Each NAND write is read back and compared.
- Stock firmware, Kickstarts and dumps never go into the repository or a release.

## The installer

A plain AArch64 program that U-Boot starts, without Emu68. `BareMetal1200/stick/keycheck` is a small program built this
way that reuses the USB driver. For the first install it is loaded over FEL.

| Needs | Exists | Work |
|---|---|---|
| HDMI picture | U-Boot driver, in both source repos | merge the two copies |
| Menus and text | `BareMetal1200/h6/floppy_h6.c`, `gui_font.h` | pull the drawing out of the menu logic |
| Keyboard, mouse, gamepad, stick | `h6/usb_h6.c`, `h6/pad_h6.c` | |
| Files on the stick | `h6/share_h6.c`, `h6/write_h6.c` | |
| NAND read | U-Boot `thea_nand.c` | speed without Linux's driver is unknown |
| NAND erase and write | Linux only: `kernel/nand/kmod/thea_nfc.c` | port |
| Stock's flash layer | `kernel/nand/ftl/thea_nand.c`, builds outside the kernel | check what it can write |
| Extract from `rootfs` | done by Linux today | read ext4, squashfs and gzip |

The NAND page is 2176 bytes, with two error-correction codewords. Everything that reads or writes must handle both.

## Extract

As the current installer does (`copy_from_stock` in `trapdoor-linux/installer/init`): Kickstarts, disk images, built-in
games. New:

- **Kernel and ramdisk**, from the `boot` partition: 16 MB, starting 16 MB into the logical image, an Android boot
  image. On the 1.0.5 dump the kernel is 9,533,704 bytes (3.10.65) and the ramdisk 2,768,273.
- **Device tree, U-Boot and monitor**, from the boot package near the start of the NAND.

Checking: half of each page had no error correction in the old reads. The ramdisk has its gzip CRC; the kernel has no
check of its own. The boot image header's SHA-1 does **not** match the dump, repaired or not, and the reason is not
known. Until it is, read twice and compare.

## Keeping stock

Our loader sits in the boot package and decides what starts.

Proven:
- our U-Boot and BL31 start from the NAND package under stock's boot0;
- our U-Boot reads the NAND;
- one tap and two taps are told apart;
- restoring stock with full pages boots.

Not finished, the chain to stock (`THEA1200Modding/docs/nand/README.md`, "Dual boot design"):
- Over FEL, stock's monitor, U-Boot and device tree reach stock U-Boot's standby wait.
- **The power button did not wake it.** Stock asks its power co-processor, which that test never gave real firmware.
  So stock's kernel has not been started this way.
- The three images are not yet on the NAND. The plan puts them in blocks 48..57, which hold the fifth copy of the
  stock boot package.

Ideas for the wake problem, neither tried: load stock's `scp` item (its load address is not yet found), or set the RTC
register (0x07000108) that tells stock's U-Boot to skip the standby wait.

## As much as possible on the stick

Decided 2026-12-30, for servicing: the NAND gets a small loader that is written once; everything else is files on a
stick. With no stick the machine starts stock.

| On the NAND | On the stick, `trapdoor/boot/` |
|---|---|
| stock `boot0` | `boot.txt`, the boot script |
| TF-A | `u-boot.bin`, U-Boot with the screen |
| a cut-down U-Boot, carrying `stockboot` | `trapdoor.bin` |

The loader runs the stick's `thea_stick`; with no stick, or if that comes back, `thea_stockboot` waits for the power
button and starts stock from its own boot package (boot/stockboot, app/stock.c). `boot/build.sh` builds all of it. The
loader is 609 KB and fits the 768 KB u-boot item of stock's package.

Tried in QEMU, both ways. **Not tried on the machine, and nothing writes it to the NAND yet.** This replaces the plan
below of keeping trapdoor at the end of the `boot` partition.

## Where trapdoor lives

Stock's flash layer manages the whole chip after the boot area, so there is no space simply "outside stock". Blocks it
does not know about may be counted against its free pool or erased.

**Preferred: the unused end of the `boot` partition.** Stock's boot image ends at 12,306,432 bytes; the last 4,470,784
(about 4.3 MB) read as blank. Stock's header, kernel and ramdisk stay as they are, so stock's own loading does not
change, and our loader reads trapdoor from the tail.

Open: the tail has to be written in the stock layout in a way stock's flash layer accepts, and trapdoor has to fit.
Emu68 was about 1 MB compressed.

**Fallback: the whole `boot` partition.** trapdoor gets 16 MB, and stock's kernel and ramdisk have to be stored and
loaded some other way. More to prove.

## Build order

Read-only steps come first.

1. Over FEL: show a menu on the TV and take input.
2. Back up the NAND to the stick. It must match a backup from the current installer. Measure the speed.
3. Extract, including kernel, ramdisk and boot package items.
4. Finish the chain to stock, up to stock's own menu on the screen.
5. Write trapdoor to the NAND and start it from power-on, then stock again.
6. Restore from a backup, from the same UI.

## Open questions

- How fast can a bare program read and write the NAND? A backup is about 570 MB.
- Can the tail of `boot` be written so that stock accepts it, through several stock starts?
- What does one tap start, and what do two taps start?
- How does an owner get from a stock machine to FEL the first time: the case button, or the USB stick method
  (`jj-0`, GPL-2.0 binary; credit required)?

## Licence

`trapdoor` is GPL-2.0 (`LICENSE`), so it can take code from both sources. Files from others keep their own notices: the
parts taken from Linux or U-Boot, the AGA chip core, lwIP (BSD), the DejaVu lettering, and Aut0mat3d's MIT commits in
`trapdoor-linux`. Anything released comes with its source.
