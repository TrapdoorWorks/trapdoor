# trapdoor

A boot choice and installer for THE A1200, with no Linux underneath. It has its own menu on the TV. The stock system
stays on the machine and still starts.

**Early:** installed on one machine. Installing needs the case open. Keep your backup.

## What it does

The first screen is a desk with a box of floppy disks, one for each thing that can be started: **The A1200** (stock)
and the apps on the USB stick ([docs/apps.md](docs/apps.md)). Their names are a list on the monitor: pick one with the
arrows, a gamepad or a click, and its disk comes to the front of the box. Enter, fire or a double click starts it.
**Settings** ([docs/prefs.md](docs/prefs.md), with the network and FTP: [docs/network.md](docs/network.md)) and
**Tools** are under the list, and the dividers at the back of the box.

| Under Tools | |
|---|---|
| Backup | saves the whole NAND to the stick, under a name you type, and checks the file against what it read |
| Restore | writes back the blocks that differ |
| Export | copies the owner's Kickstarts, disk images and built-in games, and stock's kernel and ramdisk, to `TheA1200Export` on the stick. They are licensed to the owner: do not share them |
| Check stick | looks at the stick's file system and, if you say so, repairs what pulling it out too early leaves ([docs/check-stick.md](docs/check-stick.md)) |
| Install | writes the boot loader to the NAND, so that the machine needs no PC ([docs/install.md](docs/install.md)) |
| Remove trapdoor | puts stock's boot loader back |

Once installed, the machine starts from the files on the stick. With no stick, the power button starts stock.

## Folders

| Folder | |
|---|---|
| `app/` | the program: screen, menu, the Tools jobs, starting stock and apps |
| `common/` | USB and lettering, from [BareMetal1200](https://github.com/TrapdoorWorks/BareMetal1200) at `9776828` |
| `common/nand/` | page decoding and error correction, from trapdoor-linux's `kernel/nand/ftl` |
| `common/stick/` | FAT32 and exFAT reading and writing, from BareMetal1200 |
| `common/net/` | the network: lwIP, sockets, the FTP server and the password, from BareMetal1200 at `5857e6c` |
| `common/wifi/` | the Realtek Wi-Fi driver and WPA2, from BareMetal1200 at `5857e6c` |
| `boot/` | boot loader ([boot/README.md](boot/README.md)), from [trapdoor-linux](https://github.com/TrapdoorWorks/trapdoor-linux) at `8204f74` |
| `pc/` | what starts it from a PC |
| `stock-fel/` | starts stock from a PC, without its boot0 |
| `test/` | tests on a PC, and the menu in QEMU |
| `tools/` | the serial watcher, source lines for a crash report, and `nandsum.py` to check `nand sum` against a backup |
| `docs/` | how it works ([docs/design.md](docs/design.md)) and what stock needs ([docs/booting-stock.md](docs/booting-stock.md)) |

## Building (Linux or WSL)

    ./build.sh              # out/trapdoor.bin
    boot/build.sh work      # the boot loaders, and the stick's trapdoor/boot/ in work/boot/out/stick
    test/qemu.sh            # the menu in QEMU, with pictures of it
    test/ftp.sh             # the FTP server on a PC, on images of sticks
    test/wifi.sh            # the Wi-Fi driver and WPA2 on a PC
    test/network.sh         # the network, Wi-Fi and their settings page in QEMU

`.github/workflows/build.yml` does the first two on GitHub, adds the Wi-Fi firmware to the download, runs the tests that need no stock dump, and keeps the
results with the run.

To release, run the **release** workflow from the Actions tab: choose major, minor or build, or type a version. It builds,
tags `v<version>`, publishes the zip and records the number in `VERSION`.

The owner's guide is [pc/START-HERE.txt](pc/START-HERE.txt); the build packs it with the files.

A start folder for Windows is `pc/start.cmd` and `pc/uEnv.txt` with `trapdoor.bin`, `u-boot-fel.bin` and `sunxi-fel.exe`. The build
packs it as `fel`, with a `sunxi-fel.exe` it makes from source.

## Debugging

`tools/serial.ps1` shows the serial port and sends what you type. `help` there lists the commands: read
and write memory, check the stick, or crash on purpose. A crash prints every register and the way there;
`tools/where.sh 4500241c ...` turns those addresses into source lines.

## Credits

The shape of the computer on the first screen follows
[Amiga 1200 Computer](https://www.thingiverse.com/thing:4494782) by DropPunk on Thingiverse, from a model by
Sebastien Godbille, licensed Creative Commons Attribution.
