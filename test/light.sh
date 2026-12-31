#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# When the hard drive light flashes. usage: test/light.sh [work folder]
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$(mktemp -d)}
mkdir -p "$out"
gcc -O1 -Wall -Wextra -Werror -fsanitize=address,undefined "$here/light.c" -o "$out/light"
"$out/light"
