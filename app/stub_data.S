/* SPDX-License-Identifier: GPL-2.0-only
 * stock-fel/stub.S, built by build.sh: stock.c copies it to 0x48000000. */
    .section .rodata
    .balign 16
    .global stock_stub
    .global stock_stub_end
stock_stub:
    .incbin "stub.bin"
stock_stub_end:
