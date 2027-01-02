#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# app/apps.c against a FAT32 image with good and bad app folders.   usage: test/apps.sh [work folder]
# Needs gcc, mkfs.vfat, mtools.
here=$(cd "$(dirname "$0")/.." && pwd)
w=${1:-/tmp/trapdoor-apps}
rm -rf "$w"; mkdir -p "$w/s/trapdoor/apps"
gcc -O2 -Wall -Wextra -I"$here/test/host" -I"$here/app" -I"$here/common" -I"$here/common/stick" "$here/test/apps.c" \
    "$here/app/apps.c" "$here/common/stick/share_h6.c" -o "$w/apps" || exit 1
app() { mkdir -p "$w/s/trapdoor/apps/$1/bin"; echo k > "$w/s/trapdoor/apps/$1/bin/Emu68.img"; printf "$2" > "$w/s/trapdoor/apps/$1/app.txt"; }
app linux  '\xef\xbb\xbfname=Linux - Amiberry\r\nkernel=bin\\Emu68.img\r\nargs=console=tty1 quiet\r\nnetwork=wired\r\n'
app Bare   'name=Bare Metal A1200  \nkernel=/bin/Emu68.img\ninitrd=roms/kick31.rom\nargs=\n'
app noname 'kernel=bin/Emu68.img\n'
app gone   'name=No Kernel There\nkernel=bin/nothing.img\n'
app empty  ''
mkdir "$w/s/trapdoor/apps/nofile"
truncate -s 64M "$w/stick.img"; mkfs.vfat -F 32 "$w/stick.img" > /dev/null; mcopy -s -i "$w/stick.img" "$w/s/"* ::
got=$("$w/apps" "$w/stick.img")
want='Bare|Bare Metal A1200|trapdoor/apps/Bare/bin/Emu68.img|trapdoor/apps/Bare/roms/kick31.rom|
linux|Linux - Amiberry|trapdoor/apps/linux/bin/Emu68.img||console=tty1 quiet|wired'
if [ "$got" = "$want" ]; then echo "apps: the two good folders, in order"; else echo "apps: WRONG:"; echo "$got"; exit 1; fi
