# trapdoor: design

Written 2026-12-29, brought up to date 2026-12-30. "Proven" means seen on one machine.

## What it is

A solution for THE A1200 (Allwinner H6, 512 MB RAM, 512 MB NAND) that starts straight from the boot loader, with no
Linux underneath: a menu on the TV that starts stock or an app from a USB stick, and backs up, restores, exports and
installs. **Stock must still boot.**

## Rules

- No backup, no write. The backup is on the stick and checked first.
- FEL stays the way back. Nothing here may depend on the NAND being good.
- Stock's `rootfs` and user area are not rewritten.
- Each NAND write is read back and compared.
- Stock firmware, Kickstarts and dumps never go into the repository or a release.

## As much as possible on the stick

For servicing: the NAND gets a small loader that is written once; everything else is files on a stick. With no stick
the machine starts stock.

| On the NAND | On the stick, `trapdoor/boot/` |
|---|---|
| stock `boot0` | `boot.txt`, the boot script |
| our BL31 | `u-boot.bin`, U-Boot with the screen |
| a cut-down U-Boot, carrying `stockboot` | `trapdoor.bin` |

Install writes only the first copy of stock's boot package ([install.md](install.md)). `boot0`, the other four copies,
stock's Linux and the owner's files are left as they are, so stock can be started from them
([booting-stock.md](booting-stock.md)). How the pieces hand over is in [boot/README.md](../boot/README.md).

Because the loader sits in stock's boot package, a stock firmware update that rewrites it removes trapdoor: the machine
starts stock, and Install puts trapdoor back.

## State

Proven: Backup, Restore, Export and starting stock from the menu over FEL; Install; from power-on with no stick, stock to
its login, and stock's restart back into the loader.

Not proven:
- Remove has only run in QEMU.
- Starting from power-on with the stick in has no serial log yet.
- Starting when power comes back (`poweron`, [prefs.md](prefs.md)).

- On the network ([network.md](network.md)), tried in QEMU only: an address set by hand, and the cable pulled out and put back.

Open:
- Shutting stock down stalls when it was started over FEL.
- More than one stick at a time.
- Linux from a stick ([apps.md](apps.md)).

## Sources

| Repository | What comes from it |
|---|---|
| `BareMetal1200` | screen drawing, USB, FAT32/exFAT, the network and FTP, the bare metal Amiga |
| `trapdoor-linux` | boot chain, NAND code, backup and restore logic, the owner-facing steps |
| `THEA1200Modding`, `booter`, `the1200-force-fel` | background only |

## Licence

`trapdoor` is GPL-2.0 (`LICENSE`), so it can take code from both sources. Files from others keep their own notices: the
parts taken from Linux or U-Boot, the AGA chip core, lwIP (BSD), the DejaVu lettering, and Aut0mat3d's MIT commits in
`trapdoor-linux`. Anything released comes with its source.
