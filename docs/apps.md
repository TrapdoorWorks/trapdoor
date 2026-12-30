# trapdoor: apps

Written 2026-12-29. A stick's apps are listed on the first screen; starting one is not built. Decided by the user: **a folder per app** on the stick. The rest is a proposal.

## What an app is

Something trapdoor can start from a USB stick: a kernel in the Linux arm64 "Image" form, an optional second file handed
to it as the initial ramdisk, and a command line. Both apps there are today have this shape: bare metal is
`Emu68.img` with a Kickstart, and Linux is a kernel with its ramdisk.

## On the stick

    trapdoor/apps/<folder>/app.txt

    name=Bare Metal A1200
    kernel=bin/Emu68.img
    args=

- **An app lives in its own folder** (decided by the user). Paths in `app.txt` are from that folder.
- `initrd` is optional, and bare metal needs none: the Kickstart is the one its loaded configuration names.
- `name` and `kernel` are needed. A folder without them, or whose kernel is not there, is not listed.
- The folder's name means nothing; adding an app is copying a folder.
- The app is told its folder by a property in the device tree, `/chosen/trapdoor,app-folder`, such as
  `trapdoor/apps/BareMetalAmiga`. Bare metal reads it and takes that folder for its `baremetal/` (its files are
  `configs/`, `floppies/` and so on there). Without the property it uses `baremetal/`, as before.

## On the first screen

    THE A1200
    Bare Metal A1200
    Linux - Amiberry

    TOOLS

Apps come and go as sticks are put in and taken out, and replace today's "Trapdoor" entry. Within a stick they are in
the order of their folders' names. More than about five entries need a list that scrolls.

## Starting one

trapdoor loads the files and hands the machine over itself. What the boot loader does for bare metal today
(`trapdoor-linux/boot/build.sh`), and so what has to be done here:

1. Load the kernel at 0x44000000 and the ramdisk at 0x48000000.
2. Take the boot loader's device tree, make room in it, and fill in `/chosen`: the command line and where the ramdisk is.
3. Describe the picture in it, as the boot loader's `thea_screen` does.
4. Set the AXI bus clock as that command line does.
5. Stop USB and the NAND, and jump to the kernel as an arm64 Image expects (MMU and caches off, device tree in x0).

trapdoor runs at EL2 and uses memory in the 0x45000000 to 0x52000000 range, some of it where a kernel or ramdisk
goes. What is loaded where, and what trapdoor may still use while loading, has to be laid out first.

## What is missing today

- **Starting anything but THE A1200.** The main unknown; bare metal first, as it needs least.
- **More than one stick.** The USB code handles one disk, so `USB1:` needs work there. What the number stands for
  (the socket, or the order of finding) is open.
- **Linux from a stick.** trapdoor-linux expects its system on the NAND; that is a change of its own.

## Open

- Starting by itself and remembering the last choice: see [prefs.md](prefs.md).
- Is `TheA1200Export` to be offered to apps as the place to find Kickstarts and disks?

## Order of work

1. Read the app folders of one stick and list them.
2. Start bare metal from the list.
3. A scrolling list, and a second stick.
4. Linux from a stick.
