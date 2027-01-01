#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Check stick in QEMU by the keyboard. A stick that was not ejected and has lost clusters is offered the check as the menu
# comes up, and repaired. One with two files in the same place is pulled out and put in again and offered it both times,
# turned down, then checked from Tools and left alone. A sound one is not asked about, and one with a default app starts
# it in spite of the mark. The last is pulled out while Settings are up: they go, and Tools has Remove trapdoor alone until
# it is in again. Saves pictures. Needs what test/qemu.sh and test/check.sh need, and mtools.
# usage: test/check_menu.sh [output folder]
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-/tmp/trapdoor-check}
mkdir -p "$out"
sh "$here/../build.sh" "$out" -DQEMU > "$out/build.txt" 2>&1 || { cat "$out/build.txt"; exit 1; }
for s in repair serious sound auto pulled; do
    rm -f "$out/$s.img"; truncate -s 3G "$out/$s.img"; mkfs.vfat -F 32 -s 8 "$out/$s.img" > /dev/null
    head -c 300000 /dev/urandom > "$out/a.bin"
    mmd -i "$out/$s.img" ::Games ::trapdoor ::trapdoor/config
    for i in 1 2 3 4 5; do mcopy -i "$out/$s.img" "$out/a.bin" "::Games/A long name for game $i.adf"; done
done
mmd -i "$out/auto.img" ::trapdoor/apps ::trapdoor/apps/one
printf 'name=One\nkernel=a.bin\n' | mcopy -i "$out/auto.img" - ::trapdoor/apps/one/app.txt
mcopy -i "$out/auto.img" "$out/a.bin" ::trapdoor/apps/one/a.bin
printf 'autostart=One\ndelay=3\n' | mcopy -i "$out/auto.img" - ::trapdoor/config/prefs.txt
python3 -I - "$out" <<'PY'
import struct, sys
for name in 'repair', 'serious', 'auto':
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
        elif name == 'serious':
            # the second game's chain runs into the first's: found by the first two long runs after the folders
            f.seek(fat)
            t = struct.unpack('<2000I', f.read(8000))
            ends = [c for c in range(2, 2000) if t[c] >= 0x0ffffff8]
            runs = [(a + 1, b) for a, b in zip(ends, ends[1:]) if b - a > 50]
            put(runs[1][0], runs[0][0] + 5)
PY
run() {
    w=$out/$1; shift
    stick="-drive if=none,id=s,format=raw,file=$w.img -device usb-storage,bus=x.0,drive=s"
    # one that can be pulled out and put in: QEMU 8.2 hangs on a disk that is added with device_add
    case ${w##*/} in serious | pulled) stick="-drive if=none,id=s,format=raw,file=$w.img -device usb-bot,bus=x.0,id=b -device scsi-hd,bus=b.0,drive=s" ;; esac
    rm -rf "$w"; mkdir "$w"
    mkfifo "$w/ser.in" "$w/ser.out"
    cat "$w/ser.out" > "$w/serial.txt" &
    exec 3<> "$w/ser.in"
    save() { echo "pmemsave 0x50000000 3686400 \"$w/$1.raw\""; sleep 1; }
    keys() { for k in "$@"; do echo "sendkey $k"; sleep 0.5; done; }
    {
        if [ "${w##*/}" = serious ]; then       # pulled out while the question is up, and put in again
            sleep 7; printf 'power\r' >&3; sleep 2
            echo "qom-set /machine/peripheral/b attached false"; sleep 3; save 0-no-stick
            echo "qom-set /machine/peripheral/b attached true"; sleep 4
        else
            sleep 8; printf 'power\r' >&3; sleep 1
        fi
        save 1-start
        case ${w##*/} in
        repair) keys ret; sleep 3; save 2-found ;;
        serious) keys down ret; save 1-turned-down; keys up ret down down down ret; sleep 3; save 2-found ;;
        pulled)
            keys ret down down down down ret; save 2-network
            echo "qom-set /machine/peripheral/b attached false"; sleep 3; save 3-no-stick
            keys ret; save 4-tools; keys ret; sleep 2       # Remove trapdoor, which wants a larger chip than this one
            echo "qom-set /machine/peripheral/b attached true"; sleep 4; save 5-tools-again
            keys up up ret; sleep 3; keys esc; save 6-start; echo quit; exit ;;
        sound) sleep 2; echo quit; exit ;;
        auto) sleep 12; save 2-later; echo quit; exit ;;
        esac
        keys "$@"
        for i in $(seq 25); do grep -q 'check: the stick is' "$w/serial.txt" && break; [ "${w##*/}" = serious ] && break; sleep 1; done
        sleep 1; save 3-after
        echo quit
    } | timeout -s KILL 60 qemu-system-aarch64 -machine virt,highmem=off,virtualization=on -cpu cortex-a53 -m 512 \
        -display none -kernel "$out/trapdoor.elf" -serial "pipe:$w/ser" -monitor stdio -device qemu-xhci,id=x \
        -device usb-kbd,bus=x.0 $stick > "$w/monitor.txt" 2>&1 || true
    exec 3>&-
    for f in "$w"/*.raw; do python3 -I "$here/png.py" "$f" "${f%.raw}.png"; rm "$f"; done
}
sum=$(sha256sum < "$out/serious.img")
(run repair up ret) &
(run serious ret) &
(run sound) &
(run auto) &
(run pulled) &
wait
grep -h 'check:' "$out/repair/serial.txt" "$out/serious/serial.txt"
bad=0
fsck.vfat -n "$out/repair.img" || { echo "FAILED: the repaired stick"; bad=1; }
grep -q 'check: the stick is repaired' "$out/repair/serial.txt" || { echo "FAILED: no repair"; bad=1; }
[ "$sum" = "$(sha256sum < "$out/serious.img")" ] || { echo "FAILED: the other stick was written"; bad=1; }
grep -q 'shares its space' "$out/serious/serial.txt" || { echo "FAILED: not seen"; bad=1; }
[ "$(grep -c 'stick: it was not ejected' "$out/serious/serial.txt")" = 2 ] || { echo "FAILED: nothing said of a stick put in later"; bad=1; }
grep -q 'not ejected' "$out/sound/serial.txt" && { echo "FAILED: a sound stick"; bad=1; }
grep -q 'not ejected' "$out/auto/serial.txt" && grep -q 'app: starting One' "$out/auto/serial.txt" || { echo "FAILED: the default app"; bad=1; }
grep -q 'install: FAILED: the NAND is too small' "$out/pulled/serial.txt" && grep -q 'check: the stick is in order' "$out/pulled/serial.txt" ||
    { echo "FAILED: Tools without a stick"; bad=1; }
[ $bad = 0 ] && echo "check in the menu: ok"
exit $bad
