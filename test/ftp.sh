#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# app/ftp_files.c, the FTP server and the code that writes the stick, on a PC (Linux or WSL), with the address and undefined
# behaviour sanitisers. Needs gcc, python3, curl, dosfstools, exfatprogs and iproute2. Only image files in the work folder
# are written. The four kinds of stick run side by side, the power cuts and the two connections apart from the rest, each with a loopback network of its own.
# usage: test/ftp.sh [work folder]
here=$(cd "$(dirname "$0")/.." && pwd)
w=${1:-/tmp/trapdoor-ftp}
mkdir -p "$w"
PATH=$PATH:/usr/sbin:/sbin
n=$here/common/net s=$here/common/stick
# test/host: copy_h6.h without the ARM instructions
gcc -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -I"$here/test/host" -I"$here/app" \
    -I"$n" -I"$s" -I"$here/common" "$here/test/ftp.c" "$here/app/ftp_files.c" "$n/ftp/ftp.c" "$n/access_h6.c" \
    "$n/secret_h6.c" "$s/write_h6.c" "$s/share_h6.c" "$s/store_h6.c" -o "$w/ftpserver" || exit 1
for run in {fat32,fat32b,exfat,exfat2}-{rest,cuts0,cuts1,two,twocuts}; do
    unshare -rn sh -c "ip link set lo up && exec python3 -I '$here/test/ftp.py' '$w' ${run%-*} ${run#*-}" > "$w/$run.txt" 2>&1 &
    jobs_="$jobs_ $run:$!"
done
bad=0
for j in $jobs_; do
    wait "${j#*:}" || bad=1
    echo "${j%:*}: $(grep ' checks, ' "$w/${j%:*}.txt")"
    grep -A3 'FAIL\|Traceback' "$w/${j%:*}.txt" | head -20
done
exit $bad
