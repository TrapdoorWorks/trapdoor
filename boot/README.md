# Boot

`build.sh` builds BL31, U-Boot and what Install and the stick need. It writes nothing to any machine.

    boot/build.sh [work dir]        results in <work dir>/boot/out

## What runs, from power-on, once installed

1. Stock's `boot0` loads the boot package. Its `monitor` item is our BL31 behind a stub (`loader/monitor.S`); its
   `u-boot` item is a cut-down U-Boot, the **loader**.
2. The loader looks for `trapdoor/boot/boot.txt` on a stick and runs its `thea_stick`. When no
   stick answers it switches the sockets off and on and looks again, twice.
3. `thea_stick` (`stick/boot.txt`) starts the stick's full U-Boot, the one with the screen. That reads `boot.txt` again
   and runs `thea_trapdoor`, which starts `trapdoor.bin`.
4. With no stick, `thea_stockboot` (`loader/thea_stockboot.c`) runs the program in `stockboot/`: it waits for the power
   button and starts stock from its own boot package.

## Results

| File in `boot/out` | |
|---|---|
| `stick/trapdoor/boot/` | for the stick: `boot.txt`, `u-boot.bin`, `trapdoor.bin`, and what Install reads: `loader-u-boot.bin`, `monitor.bin`, `loader.sha256` |
| `loader-fel.bin` | the loader, to try over FEL |
| `u-boot-fel.bin` | U-Boot with the screen, for starting trapdoor from a PC (`pc/start.cmd`) |
| `boot0-nand.raw`, `uboot-nand.raw` | the earlier chain from trapdoor-linux (own first stage, Linux at block 64). Built, but nothing here uses them |

| Folder | |
|---|---|
| `tf-a/` | BL31 patch |
| `u-boot/` | patches, and the NAND, lights and button code |
| `loader/`, `stockboot/`, `stick/` | the parts above |

`uEnv.txt` starts trapdoor over FEL-loaded or other U-Boot; its `thea_app` line, which starts an app, is also copied into
the stick's `boot.txt`.

## Known problems

- BL31 and the boot command still print debug output.
- The stick's U-Boot resets if it finds no stick, without a second look.
