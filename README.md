# trapdoor

A new installer and boot choice for THE A1200, with no Linux underneath. See [docs/design.md](docs/design.md).

**Phase 1 of 6:** a menu on the TV, started over FEL. None of its entries does anything yet, and nothing is written to the
machine.

| Folder | |
|---|---|
| `app/` | the program U-Boot starts: screen, menu, caches |
| `common/` | USB and lettering, from [BareMetal1200](https://github.com/TrapdoorWorks/BareMetal1200) at `9776828` |
| `boot/` | boot loader, from [trapdoor-linux](https://github.com/TrapdoorWorks/trapdoor-linux) at `8204f74` |
| `pc/` | what starts it from a PC |
| `test/` | runs the menu in QEMU |

## Building (Linux or WSL)

    ./build.sh              # out/trapdoor.bin
    boot/build.sh work      # work/boot/out/u-boot-fel.bin
    test/qemu.sh            # the menu in QEMU, with pictures of it

A start folder for Windows is `pc/start.cmd` and `pc/uEnv.txt` with `trapdoor.bin`, `u-boot-fel.bin` and `sunxi-fel.exe`.
