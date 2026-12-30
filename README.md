# trapdoor

A new installer and boot choice for THE A1200, with no Linux underneath. See [docs/design.md](docs/design.md).

**In progress:** a menu on the TV, started over FEL. It starts the stock system, and under **Tools**: **Backup**
saves the whole NAND to the USB stick and checks the file against what it read; **Restore** writes back the blocks that
differ; **Export** copies the owner's Kickstarts, disk images and built-in games, and stock's kernel and ramdisk, to
`TheA1200Export` on the stick. They are licensed to the owner: do not share them. **Install** is not built yet.

| Folder | |
|---|---|
| `app/` | the program U-Boot starts: screen, menu, caches |
| `common/` | USB and lettering, from [BareMetal1200](https://github.com/TrapdoorWorks/BareMetal1200) at `9776828` |
| `common/nand/` | page decoding and error correction, from trapdoor-linux's `kernel/nand/ftl` |
| `common/stick/` | FAT32 and exFAT reading and writing, from BareMetal1200 |
| `boot/` | boot loader, from [trapdoor-linux](https://github.com/TrapdoorWorks/trapdoor-linux) at `8204f74` |
| `pc/` | what starts it from a PC |
| `test/` | runs the menu in QEMU |
| `tools/` | the serial watcher, source lines for a crash report, and `nandsum.py` to check `nand sum` against a backup |

## Building (Linux or WSL)

    ./build.sh              # out/trapdoor.bin
    boot/build.sh work      # work/boot/out/u-boot-fel.bin
    test/qemu.sh            # the menu in QEMU, with pictures of it

A start folder for Windows is `pc/start.cmd` and `pc/uEnv.txt` with `trapdoor.bin`, `u-boot-fel.bin` and `sunxi-fel.exe`.

## Debugging

`tools/serial.ps1` shows the serial port and sends what you type. `help` there lists the commands: read
and write memory, check the stick, or crash on purpose. A crash prints every register and the way there;
`tools/where.sh 4500241c ...` turns those addresses into source lines.
