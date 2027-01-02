# trapdoor: apps

Written 2026-12-29. A stick's apps are listed on the first screen and start from there. Decided by the user: **a folder per app** on the stick. The rest is a proposal.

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
- `dtb` is optional: the app's own device tree. Without it the app gets U-Boot's. Linux needs its own.
- `initrd` is optional, and bare metal needs none: the Kickstart is the one its loaded configuration names.
- `network=wired` is optional, for an app without Wi-Fi: trapdoor's web page says so before it starts it over Wi-Fi.
- `name` and `kernel` are needed. A folder without them, or whose kernel is not there, is not listed.
- The folder's name means nothing; adding an app is copying a folder.
- The app is told its folder by a property in the device tree, `/chosen/trapdoor,app-folder`, such as
  `trapdoor/apps/BareMetalAmiga`. Bare metal reads it and takes that folder for its `baremetal/` (its files are
  `configs/`, `floppies/` and so on there). Without the property it uses `baremetal/`, as before.

## On the first screen

    THE A1200
    Bare Metal A1200
    Linux - Amiberry

    Settings    Tools

Apps come and go as sticks are put in and taken out. Within a stick they are in the order of their folders' names. Four
systems show at once; more scroll.

## Starting one

trapdoor does not load the app itself: it hands back to the boot loader, which knows how.

1. trapdoor writes what to load, as text, at 0x43300000 (`app_dir`, `app_kernel`, `app_initrd`, `app_args`). At
   0x43301000 it leaves the time, if the network has brought it, so that the app need not wait for that again
   ([app/launch.h](../app/launch.h)).
2. It stops USB, puts the CPU's clock back, turns its MMU and caches off and returns from `go` (app/start.S).
3. The boot loader's script, `thea_app` in [boot/uEnv.txt](../boot/uEnv.txt), loads the files from the stick, sets the
   AXI clock, fills in `/chosen` (command line, ramdisk, `trapdoor,app-folder`) and starts the kernel with `booti`.
4. If that fails it says so and resets the machine.

Tried in QEMU with a plain U-Boot, as far as bare metal running from its folder, and on the machine over FEL. From the
NAND the script comes with the stick's `boot.txt` ([boot/README.md](../boot/README.md)); no serial log of that yet.

## What is missing today

- **More than one stick.** The USB code handles one disk, so `USB1:` needs work there. What the number stands for
  (the socket, or the order of finding) is open.
- **Linux from a stick.** trapdoor-linux expects its system on the NAND; that is a change of its own.

## Open

- Starting by itself and remembering the last choice: see [prefs.md](prefs.md).
- Is `TheA1200Export` to be offered to apps as the place to find Kickstarts and disks?

## Order of work

1. A second stick.
2. Linux from a stick.
