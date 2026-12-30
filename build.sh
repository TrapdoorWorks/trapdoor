#!/bin/sh
# Build trapdoor's program.   usage: ./build.sh [output folder] [extra gcc flags]
# Needs aarch64-linux-gnu-gcc. The boot loader is built by boot/build.sh.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/out}
[ $# -gt 0 ] && shift
mkdir -p "$out"
common=$here/common
# the program stock is entered through (stock-fel/stub.S), carried inside ours. The 1 KB of zeros is where a monitor of
# our own would go; that path of it is not used.
head -c 1024 /dev/zero > "$out/zero.bin"
aarch64-linux-gnu-gcc -c -DBL31_FILE='"zero.bin"' -Wa,-I"$out" "$here/stock-fel/stub.S" -o "$out/stub.o"
aarch64-linux-gnu-objcopy -O binary --only-section=.text "$out/stub.o" "$out/stub.bin"
aarch64-linux-gnu-gcc -mgeneral-regs-only -mstrict-align -DNAND_WRITE -ffreestanding -U_FORTIFY_SOURCE -fno-pic -fno-stack-protector -fno-omit-frame-pointer -fno-optimize-sibling-calls -g -nostdlib -static \
    -O2 -Wall -Wextra -I"$here/app" -I"$common" -I"$common/nand" -I"$common/stick" -Wa,-I"$here/app" -Wa,-I"$out" -Wl,-T,"$here/app/link.ld" -Wl,--build-id=none "$@" \
    "$here"/app/*.S "$here"/app/*.c "$common"/*.c "$common"/nand/*.c "$common"/stick/*.c -lgcc -o "$out/trapdoor.elf"
aarch64-linux-gnu-objcopy -O binary "$out/trapdoor.elf" "$out/trapdoor.bin"
ls -l "$out/trapdoor.bin"
