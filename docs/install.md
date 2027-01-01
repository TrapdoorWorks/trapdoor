# Install

Written 2026-12-30. Built (app/install.c, app/package.c) and tried in QEMU with a stock dump as the chip.
**Installed on one machine on 2026-12-30** (stock 1.0.5); it starts from the NAND.

## How it is done

**The first time**, with nothing of trapdoor on the NAND yet, it has to be started from a PC:

1. Take off the cover.
2. Hold the FEL button and start the machine.
3. Run `start.cmd` on the PC. trapdoor starts from the PC, not from the NAND.
4. Tools, Install.

**An update**, on a machine that already starts trapdoor from the NAND: put the new files on the stick, power on as
usual, and choose Tools, Install. No PC and no open case. It writes the same blocks in the same way, with the same
checks. Done this way on one machine, 2026-12-30.

FEL is still the way back if a new loader does not start (below).

## What is written

**Blocks 8 to 17**: the first of the five copies of stock's boot package. Nothing else: not `boot0`, not the other four
copies, not Linux or the owner's files.

In the package only two or three items change. Their places and lengths stay, so `boot0` finds them as before.

| Item | Becomes | From the stick |
|---|---|---|
| `u-boot` | 4 KB of zeros, then our loader | `trapdoor/boot/loader-u-boot.bin` |
| `monitor` | a stub that moves our BL31 to `0x104000`, then BL31 | `trapdoor/boot/monitor.bin` |
| `scp` | zeros, as trapdoor-linux does | |

The package is made on the machine from the machine's own copy, so no stock data is shipped:

1. Read a stock copy and blocks 8 to 17, raw.
2. Take the package out of a stock copy, replace the items, set the checksum at `+0x14` (the sum of all words, with
   that word read as `0x5F0A6C39`).
3. Encode the package's pages with `thea_page_encode176`, with the tags of that copy's pages. Pages behind the package
   are that copy's too. Only blocks that then differ from the chip are written.

## When it refuses

Nothing is written unless all of these hold.

- The NAND is the chip we know, and none of blocks 8 to 17 is marked bad.
- One of the other four copies holds a whole package of stock 1.0.5; it is the one worked from. The loader can only
  start 1.0.5, so on anything else a machine without a stick would not start.
- Blocks 8 to 17 hold stock 1.0.5, a loader of ours, or a half-written package.
- A backup on the stick (`trapdoor/backups/backup-NAME.raw` with its `.txt`; or one from before, in `trapdoor/`
  with its `.sha256`) has the same four copies as the chip and is whole
  by its sum. The rest of the chip is not compared: stock changes its own data every time it runs.
- The stick has the two files above and what the loader runs: `boot.txt`, `u-boot.bin`, `trapdoor.bin`.
- The two files match the SHA-256 sums in `trapdoor/boot/loader.sha256`, and the loader fits the 768 KB item.

Then the screen says what will be written and asks for a key held for 3 seconds, as Restore does.

## Writing

Block 8 is erased first and written last; each block is programmed, read back and compared, with the retries Restore
has. The whole package is then read again and its checksum computed.

If power fails part way there is no package at block 8 and `boot0` takes the next copy: the machine starts stock.

## Remove

Tools, Remove trapdoor: copies the package from a whole stock copy (blocks 18 and up) back over blocks 8 to 17, with the
same checks. It needs no files and no stick: with none in, it is the one job Tools shows. Restore from a backup also does it.

## If the loader is written but does not start

`boot0` only passes over a copy whose checksum is wrong. A loader that is whole and hangs is not passed over. The way
back is the way in: FEL, `start.cmd`, Remove trapdoor. `start.cmd` uses nothing on the NAND.

## Tests

- `test/package.sh <dump> <loader-u-boot.bin> <monitor.bin>`: on the PC. Encoding a stock copy again gives the first
  copy back byte for byte.
- In QEMU (first 64 blocks of the dump as the chip): Install wrote the same bytes as the PC build of the package, only
  blocks 8 to 15 changed, and Remove left the chip as it began.

- `test/remove.sh <dump> <loader-u-boot.bin> <monitor.bin>`: Remove in QEMU with no stick, by the keyboard. The chip is the
  dump again, byte for byte.

## Seen on the machine

2026-12-30: Install wrote blocks 9 to 16, then 8. From power-on: stock's `boot0`, our BL31 and loader; with no stick,
the power button started stock to its login, and stock's restart came back through the loader. The user reports that
everything works.

2026-12-31: the user ran Remove on the machine with no stick in. It wrote 8 blocks, and the machine then started stock.

## Not proven

- One machine only.
- BL31 still has debug traces (`boot/tf-a/README.md`). Removing them means testing it again.
