#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""The files to push, made from stock's own.   usage: prepare.py <folder with stock's items> <output folder>

Takes u-boot.bin, monitor.bin, dtb.bin, soc-cfg.bin, scp.bin and boot0.bin, out of a backup of the machine's own NAND
(boot package items and boot0). None of them belong in this repository."""
import os, shutil, struct, sys

src, out = sys.argv[1], sys.argv[2]
read = lambda n: open(os.path.join(src, n), 'rb').read()
write = lambda n, d: open(os.path.join(out, n), 'wb').write(d)
os.makedirs(out, exist_ok=True)

# U-Boot: two functions made to return at once, for stock 1.0.5
#   0x9010  rewrite boot0 in the NAND: it does so when started without a stock boot0
#   0x7b34  wait for the helper processor to report the other cores off (added before that processor was started
#           here, and not tried without since)
u = bytearray(read('u-boot.bin'))
for at, was in ((0x9010, '38402de9'), (0x7b34, '08402de9')):
    assert u[at:at + 4].hex() == was, 'not the U-Boot these offsets are for'
    u[at:at + 8] = bytes.fromhex('0000a0e3' '1eff2fe1')        # mov r0, #0 ; bx lr
words = struct.unpack('<%dI' % (len(u) // 4), u)
struct.pack_into('<I', u, 12, (sum(words) - words[3] + 0x5F0A6C39) & 0xffffffff)
write('stock-u-boot.bin', u)

# the monitor, without its one DMA security write (it hangs the bus when started this way)
m = bytearray(read('monitor.bin'))
assert m[0x7ec:0x7f0].hex() == '020000b9', 'not the monitor this offset is for'
m[0x7ec:0x7f0] = bytes.fromhex('1f2003d5')                     # nop
write('monitor-nodma.bin', m)

# the helper processor's firmware, split and patched as boot0 does it: the first 0x18000 bytes go to SRAM, the next
# 0x4000 to DRAM, and boot0's DRAM parameters (its header, 0x38..0xb8) over offset 0x4008
scp, boot0 = read('scp.bin'), read('boot0.bin')
sram = bytearray(scp[:0x18000])
sram[0x4008:0x4088] = boot0[0x38:0xb8]
write('scp-sram.bin', sram)
write('scp-dram.bin', scp[0x18000:].ljust(0x4000, b'\0'))

write('stock-dtb.bin', read('dtb.bin'))
shutil.copy(os.path.join(src, 'soc-cfg.bin'), out)
