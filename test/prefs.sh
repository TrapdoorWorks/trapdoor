#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# app/prefs.c on a PC.   usage: test/prefs.sh [work folder]
here=$(cd "$(dirname "$0")/.." && pwd)
w=${1:-/tmp/trapdoor-prefs}
mkdir -p "$w"
gcc -O1 -g -Wall -Wextra -fsanitize=address,undefined -I"$here/app" "$here/test/prefs.c" "$here/app/prefs.c" -o "$w/prefs" &&
    "$w/prefs"
