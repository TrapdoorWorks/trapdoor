#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# The network in QEMU, from outside: a USB Ethernet adapter, a stick and the menu (test/network.py). Three machines side by
# side, each with a loopback network of its own. Needs what test/qemu.sh and test/ftp.sh do, and mtools.
# usage: test/network.sh [work folder]
here=$(cd "$(dirname "$0")/.." && pwd)
w=${1:-/tmp/trapdoor-network}
mkdir -p "$w"
PATH=$PATH:/usr/sbin:/sbin
sh "$here/build.sh" "$w" -DQEMU > "$w/build.txt" 2>&1 || { cat "$w/build.txt"; exit 1; }
for part in files menu plugs; do
    unshare -rn sh -c "ip link set lo up && exec python3 -I '$here/test/network.py' '$w' $part" > "$w/$part.txt" 2>&1 &
    jobs_="$jobs_ $part:$!"
done
bad=0
for j in $jobs_; do
    wait "${j#*:}" || bad=1
    echo "== ${j%:*}"
    cat "$w/${j%:*}.txt"
done
exit $bad
