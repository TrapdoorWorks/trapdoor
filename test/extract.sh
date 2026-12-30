#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Run app/extract.c on a backup and compare what comes out with what debugfs, unsquashfs and Python's gzip make of the
# same partitions, then run it once more onto FAT32 and exFAT images and check those.   usage: test/extract.sh <backup.raw> <work folder>
# Needs gcc, debugfs, unsquashfs, python3, mkfs.vfat, mtools; mkfs.exfat and fsck.exfat for exFAT. The work folder gets
# about 3 GB.
here=$(cd "$(dirname "$0")/.." && pwd)
raw=$1 w=$2
rm -rf "$w"; mkdir -p "$w/ref"
gcc -O2 -Wall -Wextra -I"$here/app" -I"$here/test/host" -I"$here/common" -I"$here/common/nand" -I"$here/common/stick" "$here/test/extract.c" "$here/app/extract.c" \
    "$here/app/inflate.c" "$here/app/files_stick.c" "$here/common/nand/thea_nand.c" "$here/common/stick/write_h6.c" \
    "$here/common/stick/share_h6.c" -o "$w/extract" || exit 1
"$w/extract" "$raw" "$w/out" || exit 1

# the reference: the partitions, cut out of what came off the chip by the same flash layer, read by other tools
cat > "$w/dump.c" <<'C'
#include <stdio.h>
#include <stdlib.h>
#include "thea_nand.h"
static FILE *chip;
void *thea_alloc(size_t n) { return malloc(n); }
static int rd(void *c, uint32_t row, uint8_t *to) { (void)c; return fseek(chip, (long)row * THEA_RAW176, SEEK_SET) || fread(to, 1, THEA_RAW176, chip) != THEA_RAW176; }
int main(int argc, char **argv)
{
    static struct thea_ftl f; static uint8_t b[1 << 16];
    chip = fopen(argv[1], "rb"); thea_nand_init();
    if (argc != 3 || !chip || thea_ftl_open(&f, rd, 0, 0, THEA_SCAN_FOOTER)) return 1;
    const struct thea_part *p = thea_ftl_find_part(&f, "rootfs"); FILE *o = fopen(argv[2], "wb");
    for (uint64_t at = 0; p && at < p->size; at += sizeof b) { size_t n = p->size - at < sizeof b ? p->size - at : sizeof b; if (thea_ftl_read(&f, p->offset + at, b, n)) return 2; fwrite(b, 1, n, o); }
    return fclose(o) || !p;
}
C
gcc -O2 -I"$here/common/nand" "$w/dump.c" "$here/common/nand/thea_nand.c" -o "$w/dump" && "$w/dump" "$raw" "$w/rootfs.img" || exit 1
mkdir -p "$w/ref/Kickstarts" "$w/ref/Disks" "$w/ref/Games"
debugfs -R "rdump /usr/share/amiberry/kickstarts $w/ref" "$w/rootfs.img" 2>/dev/null
mv "$w/ref/kickstarts/"* "$w/ref/Kickstarts/"
debugfs -R "dump /usr/share/manhattan/resources.bod $w/resources.bod" "$w/rootfs.img" 2>/dev/null
python3 -I - "$w" <<'PY'
import os, re, shutil, subprocess, sys, zlib
w = sys.argv[1]
d = open(w + '/resources.bod', 'rb').read()
for m in re.finditer(b'hsqs', d):
    if d[m.start() + 28:m.start() + 30] != b'\4\0':
        continue
    subprocess.run(['unsquashfs', '-o', str(m.start()), '-d', w + '/sq', '-f', w + '/resources.bod'], capture_output=True)
    for top, _, files in os.walk(w + '/sq'):
        for n in files:
            if re.search(r'\.(vhd|uae|hdf|iso|cue|bin|adf|img)$', n, re.I) and not os.path.exists(w + '/ref/Disks/' + n):
                shutil.move(top + '/' + n, w + '/ref/Disks/' + n)
    shutil.rmtree(w + '/sq', ignore_errors=True)
for m in re.finditer(rb'\x1f\x8b\x08\x08', d):
    name = d[m.start() + 10:d.find(b'\0', m.start() + 10)]
    if name.endswith(b'.uss'):
        path = w + '/ref/Games/' + name.decode()
        if not os.path.exists(path):
            open(path, 'wb').write(zlib.decompressobj(31).decompress(d[m.start():m.start() + 40000000]))
PY
for f in Kickstarts Disks Games; do
    if diff -r "$w/ref/$f" "$w/out/$f" > /dev/null; then echo "$f: $(ls "$w/out/$f" | wc -l) files, the same";
    else echo "$f: DIFFER"; diff -rq "$w/ref/$f" "$w/out/$f" | head -5; fi
done
ls -l "$w/out/System"; file "$w/out/System/ramdisk"; gzip -t "$w/out/System/ramdisk" && echo "ramdisk: its gzip check is right"

# onto a stick: the same files must be on it, and its file system sound. Small clusters on the first: the hard case
# for folders, which are never made longer
for kind in "fat32:mkfs.vfat -F 32 -s 1" "fat32big:mkfs.vfat -F 32 -s 64" "exfat:mkfs.exfat"; do
    name=${kind%%:*} make=${kind#*:}
    command -v ${make%% *} > /dev/null || { echo "$name: no ${make%% *}, not tried"; continue; }
    rm -f "$w/$name.img"; size=1G; [ $name = fat32big ] && size=3G
    truncate -s $size "$w/$name.img"; $make "$w/$name.img" > /dev/null || exit 1
    echo "== $name"; "$w/extract" "$raw" "$w/$name.img"
    "$w/extract" "$raw" "$w/$name.img"          # again: everything is there, nothing is written
    case $name in
        fat32*) fsck.vfat -n "$w/$name.img" | tail -2
               rm -rf "$w/back"; mkdir "$w/back"; mcopy -s -i "$w/$name.img" ::TheA1200Export "$w/back/"
               diff -r "$w/out" "$w/back/TheA1200Export" > /dev/null && echo "$name: the files are the same" || echo "$name: DIFFER" ;;
        exfat) command -v fsck.exfat > /dev/null && fsck.exfat -n "$w/$name.img" | tail -2 ;;
    esac
    rm -f "$w/$name.img"
done
