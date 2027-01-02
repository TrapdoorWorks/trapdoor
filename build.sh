#!/bin/sh
# Build trapdoor's program.   usage: ./build.sh [output folder] [extra gcc flags]
# PROGRAM_EXTRA: more flags and files for the program alone (test/network.sh).
# APP_VERSION: what it says its version is. Without it, the last release's with "+local".
# Needs aarch64-linux-gnu-gcc. The boot loader is built by boot/build.sh.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/out}
[ $# -gt 0 ] && shift
mkdir -p "$out"
common=$here/common
net=$common/net
wifi=$common/wifi
# the program stock is entered through (stock-fel/stub.S), carried inside ours. The 1 KB of zeros is where a monitor of
# our own would go; that path of it is not used.
head -c 1024 /dev/zero > "$out/zero.bin"
aarch64-linux-gnu-gcc -c -DBL31_FILE='"zero.bin"' -Wa,-I"$out" "$here/stock-fel/stub.S" -o "$out/stub.o"
aarch64-linux-gnu-objcopy -O binary --only-section=.text "$out/stub.o" "$out/stub.bin"
# which sources this is made from: the API says it, so that a program on a PC knows what is running
build_id=$(cd "$here" && find app common stock-fel build.sh -type f | LC_ALL=C sort | xargs cat | sha256sum | cut -c1-12)
echo "$build_id" > "$out/build-id.txt"
version=${APP_VERSION:-$(tr -d '\r\n' < "$here/VERSION")+local}
aarch64-linux-gnu-gcc -DBUILD_ID="\"$build_id\"" -DAPP_VERSION="\"$version\"" -mgeneral-regs-only -mstrict-align -DNAND_WRITE -ffreestanding -U_FORTIFY_SOURCE -fno-pic -fno-stack-protector -fno-omit-frame-pointer -fno-optimize-sibling-calls -mno-outline-atomics -g -nostdlib -static \
    -O2 -Wall -Wextra -I"$here/app" -I"$common" -I"$common/nand" -I"$common/stick" -I"$net" -I"$net/lwip/src/include" -I"$wifi" \
    -Wa,-I"$here/app" -Wa,-I"$out" -Wl,-T,"$here/app/link.ld" -Wl,--build-id=none "$@" \
    "$here"/app/*.S "$here"/app/*.c "$common"/*.c "$common"/nand/*.c "$common"/stick/*.c \
    "$net"/*.c "$net"/ftp/*.c "$wifi"/*.c $(find "$net/lwip/src" -name '*.c' | sort) ${PROGRAM_EXTRA:-} -lgcc -o "$out/trapdoor.elf"
aarch64-linux-gnu-objcopy -O binary "$out/trapdoor.elf" "$out/trapdoor.bin"
ls -l "$out/trapdoor.bin"

# the small program the boot loader carries, to start stock when there is no stick (boot/loader.sh)
aarch64-linux-gnu-gcc -DNO_LOG -mgeneral-regs-only -mstrict-align -ffreestanding -U_FORTIFY_SOURCE -fno-pic -fno-stack-protector \
    -fno-omit-frame-pointer -fno-optimize-sibling-calls -ffunction-sections -fdata-sections -g -nostdlib -static -Os -Wall -Wextra \
    -I"$here/app" -I"$common" -I"$common/nand" -I"$common/stick" -Wa,-I"$here/app" -Wa,-I"$out" -Wl,-T,"$here/app/link.ld" \
    -Wl,--build-id=none -Wl,--gc-sections "$@" \
    "$here"/app/start.S "$here"/app/stub_data.S "$here"/app/console.c "$here"/app/mmu.c "$here"/app/nand.c \
    "$here"/app/stock.c "$here"/app/stock_items.c "$common"/nand/*.c "$here"/boot/stockboot/main.c -lgcc -o "$out/stockboot.elf"
aarch64-linux-gnu-objcopy -O binary "$out/stockboot.elf" "$out/stockboot.bin"
ls -l "$out/stockboot.bin"
