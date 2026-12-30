#!/bin/sh
# Build trapdoor's program.   usage: ./build.sh [output folder] [extra gcc flags]
# Needs aarch64-linux-gnu-gcc. The boot loader is built by boot/build.sh.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/out}
[ $# -gt 0 ] && shift
mkdir -p "$out"
common=$here/common
aarch64-linux-gnu-gcc -mgeneral-regs-only -mstrict-align -DNAND_WRITE -ffreestanding -U_FORTIFY_SOURCE -fno-pic -fno-stack-protector -fno-omit-frame-pointer -fno-optimize-sibling-calls -g -nostdlib -static \
    -O2 -Wall -Wextra -I"$here/app" -I"$common" -I"$common/nand" -I"$common/stick" -Wa,-I"$here/app" -Wl,-T,"$here/app/link.ld" -Wl,--build-id=none "$@" \
    "$here"/app/*.S "$here"/app/*.c "$common"/*.c "$common"/nand/*.c "$common"/stick/*.c -lgcc -o "$out/trapdoor.elf"
aarch64-linux-gnu-objcopy -O binary "$out/trapdoor.elf" "$out/trapdoor.bin"
ls -l "$out/trapdoor.bin"
