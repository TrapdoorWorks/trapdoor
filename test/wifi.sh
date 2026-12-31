#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# common/wifi/ on a PC, with the address and undefined behaviour sanitisers: the adapter against a model of the chip, WPA2
# against the published examples and a pretend access point. usage: test/wifi.sh [work folder]
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-/tmp/trapdoor-wifi}
mkdir -p "$out"
w=$here/common/wifi
build() { gcc -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -I"$w" "$@"; }
build "$here/test/wifi_chip.c" "$w"/wifi_h6.c "$w"/wifi_sta_h6.c "$w"/wifi_crypto_h6.c -o "$out/chip"
"$out/chip"
build "$here/test/wifi_join.c" "$w"/wifi_sta_h6.c "$w"/wifi_crypto_h6.c -o "$out/join"
"$out/join"
