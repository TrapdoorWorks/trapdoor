#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Tools, Check stick, in QEMU by the keyboard: a stick that was not ejected and has lost clusters is repaired, and one with
# two files in the same place is left alone. Saves pictures. Needs what test/qemu.sh and test/check.sh need, and mtools.
# usage: test/check_menu.sh [output folder]
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-/tmp/trapdoor-check}
mkdir -p "$out"
sh "$here/../build.sh" "$out" -DQEMU > "$out/build.txt" 2>&1 || { cat "$out/build.txt"; exit 1; }
for s in repair serious; do
    rm -f "$out/$s.img"; truncate -s 3G "$out/$s.img"; mkfs.vfat -F 32 -s 8 "$out/$s.img" > /dev/null
    head -c 300000 /dev/urandom > "$out/a.bin"
    mmd -i "$out/$s.img" ::Games ::trapdoor ::trapdoor/config
    for i in 1 2 3 4 5; do mcopy -i "$out/$s.img" "$out/a.bin" "::Games/A long name for game $i.adf"; done
done
python3 -I - "$out" <<'PY'
import struct, sys
for name in 'repair', 'serious':
    with open('%s/%s.img' % (sys.argv[1], name), 'r+b') as f:
        b = f.read(512)
        fat, fats, size = struct.unpack_from('<H', b, 14)[0] * 512, b[16], struct.unpack_from('<I', b, 36)[0] * 512
        def put(c, x):
            for k in range(fats):
                f.seek(fat + k * size + 4 * c), f.write(struct.pack('<I', x))
        f.seek(65), f.write(b'\1')
        put(1, 0x07ffffff)
        if name == 'repair':
            for c in range(300000, 305000):
                put(c, c + 1 if c < 304999 else 0x0fffffff)
        else:
            # the second game's chain runs into the first's: found by the first two long runs after the folders
            f.seek(fat)
            t = struct.unpack('<2000I', f.read(8000))
            ends = [c for c in range(2, 2000) if t[c] >= 0x0ffffff8]
            runs = [(a + 1, b) for a, b in zip(ends, ends[1:]) if b - a > 50]
            put(runs[1][0], runs[0][0] + 5)
PY
run() {
    w=$out/$1; shift
    rm -rf "$w"; mkdir "$w"
    mkfifo "$w/ser.in" "$w/ser.out"
    cat "$w/ser.out" > "$w/serial.txt" &
    exec 3<> "$w/ser.in"
    save() { echo "pmemsave 0x50000000 3686400 \"$w/$1.raw\""; sleep 1; }
    keys() { for k in "$@"; do echo "sendkey $k"; sleep 0.5; done; }
    {
        sleep 8; printf 'power\r' >&3; sleep 2
        keys up ret; save 1-tools
        keys down down down ret; sleep 3; save 2-found
        keys "$@"
        for i in $(seq 25); do grep -q 'check: the stick is' "$w/serial.txt" && break; [ "${w##*/}" = serious ] && break; sleep 1; done
        sleep 1; save 3-after
        echo quit
    } | timeout -s KILL 60 qemu-system-aarch64 -machine virt,highmem=off,virtualization=on -cpu cortex-a53 -m 512 \
        -display none -kernel "$out/trapdoor.elf" -serial "pipe:$w/ser" -monitor stdio -device qemu-xhci,id=x \
        -device usb-kbd,bus=x.0 -drive "if=none,id=s,format=raw,file=$w.img" -device usb-storage,bus=x.0,drive=s > "$w/monitor.txt" 2>&1 || true
    exec 3>&-
    for f in "$w"/*.raw; do python3 -I "$here/png.py" "$f" "${f%.raw}.png"; rm "$f"; done
}
sum=$(sha256sum < "$out/serious.img")
(run repair up ret) &
(run serious ret) &
wait
grep -h 'check:' "$out/repair/serial.txt" "$out/serious/serial.txt"
bad=0
fsck.vfat -n "$out/repair.img" || { echo "FAILED: the repaired stick"; bad=1; }
grep -q 'check: the stick is repaired' "$out/repair/serial.txt" || { echo "FAILED: no repair"; bad=1; }
[ "$sum" = "$(sha256sum < "$out/serious.img")" ] || { echo "FAILED: the other stick was written"; bad=1; }
grep -q 'shares its space' "$out/serious/serial.txt" || { echo "FAILED: not seen"; bad=1; }
[ $bad = 0 ] && echo "check in the menu: ok"
exit $bad
