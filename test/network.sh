#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# The network in QEMU, from outside: a USB Ethernet adapter, a stick and the menu (test/network.py). The machines run side by
# side, each with a loopback network of its own. Needs what test/qemu.sh and test/ftp.sh do, and mtools.
# The wifi- ones have a pretend Wi-Fi adapter and router built in (test/wifi_air.c), as QEMU has neither.
# usage: test/network.sh [work folder]
here=$(cd "$(dirname "$0")/.." && pwd)
w=${1:-/tmp/trapdoor-network}
mkdir -p "$w"
PATH=$PATH:/usr/sbin:/sbin
sh "$here/build.sh" "$w" -DQEMU > "$w/build.txt" 2>&1 &
plain=$!
extra="$here/test/wifi_air.c"
for f in usb_h6_adapter usb_h6_wifi_{present,generation,chip,out_pipes,reg,send,receive} ecm_h6_{present,link,send,receive}; do
    extra="$extra -Wl,--wrap=$f"
done
PROGRAM_EXTRA=$extra sh "$here/build.sh" "$w/air" -DQEMU > "$w/build-air.txt" 2>&1 || { cat "$w/build-air.txt"; exit 1; }
wait $plain || { cat "$w/build.txt"; exit 1; }
for part in ${PARTS:-files menu mouse names address clock plugs api apps wifi-join wifi-router wifi-adapter wifi-cable wifi-dead}; do
    # four at a time: with all of them at once keys and double clicks come too late on a PC of 16 processors
    while [ "$(jobs -rp | wc -l)" -ge 4 ]; do sleep .3; done
    unshare -rn sh -c "ip link set lo up && exec timeout 110 python3 -I '$here/test/network.py' '$w' $part" > "$w/$part.txt" 2>&1 &
    jobs_="$jobs_ $part:$!"
done
bad=0
for j in $jobs_; do
    wait "${j#*:}" || bad=1
    echo "== ${j%:*}"
    cat "$w/${j%:*}.txt"
done
exit $bad
