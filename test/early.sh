#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# What works while trapdoor still looks for THE A1200, which takes some seconds: the apps are listed, one chosen from the
# menu starts at once, a default app too, and the highlight stays on its app when THE A1200 comes in above it. In QEMU,
# with a chip that is slow to look through. Saves pictures. Needs what test/qemu.sh needs, and mtools.
# usage: test/early.sh [output folder]
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-/tmp/trapdoor-early}
mkdir -p "$out"
sh "$here/../build.sh" "$out" -DQEMU > "$out/build.txt" 2>&1 || { cat "$out/build.txt"; exit 1; }
stick() {       # name, more for prefs.txt. poweron: the serial monitor, which could switch the menu on, waits for the check
    i=$out/$1.img; rm -f "$i"; truncate -s 300M "$i"; mkfs.vfat -F 32 -s 1 "$i" > /dev/null
    mmd -i "$i" ::trapdoor ::trapdoor/config ::trapdoor/apps ::trapdoor/apps/one ::trapdoor/apps/two
    for a in one two; do
        printf 'name=App %s\nkernel=a.bin\n' $a | mcopy -i "$i" - ::trapdoor/apps/$a/app.txt
        echo x | mcopy -i "$i" - ::trapdoor/apps/$a/a.bin
    done
    printf "poweron=yes\n$2" | mcopy -i "$i" - ::trapdoor/config/prefs.txt
}
stick key ''
stick default 'autostart=App two\ndelay=1\n'
stick found ''
stick last 'remember=yes\nlast=The A1200\n'
stick after ''
run() {         # name, microseconds a page, 1 if THE A1200 is found
    w=$out/$1; n=$1; rm -rf "$w"; mkdir "$w"
    mkfifo "$w/ser.in" "$w/ser.out"
    cat "$w/ser.out" > "$w/serial.txt" &
    exec 3<> "$w/ser.in"
    until_() { k=0; while ! grep -q "$1" "$w/serial.txt" && [ $k -lt 150 ]; do sleep 0.2; k=$((k + 1)); done; }
    save() { echo "pmemsave 0x50000000 3686400 \"$w/$1.raw\""; sleep 0.5; }
    {
        until_ 'app: App two'
        case $n in after) until_ 'looked for' ;; esac
        sleep 0.5
        case $n in
        key | after) echo "sendkey down"; sleep 0.5; echo "sendkey ret"; until_ 'app: starting\|not started'; sleep 1 ;;
        default) until_ 'app: starting\|not started'; sleep 1 ;;
        found | last) save 1-before; until_ 'looked for'; sleep 1; save 2-after; echo "sendkey ret"; until_ 'app: starting\|not started'; sleep 1 ;;
        esac
        echo quit
    } | timeout -s KILL 60 qemu-system-aarch64 -machine virt,highmem=off,virtualization=on -cpu cortex-a53 -m 512 \
        -display none -kernel "$out/trapdoor.elf" -serial "pipe:$w/ser" -monitor stdio \
        -device loader,addr=0x51ff0008,data="$2",data-len=4 -device loader,addr=0x51ff000c,data="$3",data-len=4 \
        -device qemu-xhci,id=x -device usb-kbd,bus=x.0 \
        -drive if=none,id=s,format=raw,file="$out/$n.img" -device usb-storage,bus=x.0,drive=s > "$w/monitor.txt" 2>&1 || true
    exec 3>&-
    for f in "$w"/*.raw; do [ -f "$f" ] && python3 -I "$here/png.py" "$f" "${f%.raw}.png"; done
    return 0
}
run key 5000 0 & run default 5000 0 & run found 3000 1 & run last 3000 1 & run after 500 1 &
wait
bad=0
is() { if "$@"; then echo "ok   $what"; else echo "FAIL $what"; bad=1; fi; }
line() { grep -a -n "$2" "$out/$1/serial.txt" | head -1 | cut -d: -f1; }
early() { [ -n "$(line $1 "$2")" ] && [ -z "$(line $1 'looked for')" ]; }
what='an app chosen by key starts during the check' is early key 'app: starting App'
what='the default app starts during the check' is early default 'app: starting App two'
what='the apps are listed before the check is done' is test "$(line found 'app: App two')" -lt "$(line found 'looked for')"
what='the highlight stays on its app' is grep -a -q 'app: starting App' "$out/found/serial.txt"
what='started last: THE A1200 takes the highlight' is grep -a -q 'stock: not started' "$out/last/serial.txt"
what='after the check, an app starts as ever' is grep -a -q 'app: starting App' "$out/after/serial.txt"
exit $bad
