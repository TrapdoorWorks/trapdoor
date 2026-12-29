#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# The source lines of the addresses in a crash report.   usage: tools/where.sh ADDR... (hex, as printed)
# Uses out/trapdoor.elf, which must be from the same build as what crashed.
here=$(cd "$(dirname "$0")" && pwd)
for a in "$@"; do aarch64-linux-gnu-addr2line -pfie "$here/../out/trapdoor.elf" "0x${a#0x}"; done
