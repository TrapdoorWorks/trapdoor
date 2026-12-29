# Stock over FEL

Starts the stock system on THE A1200 from a PC, without stock's boot0: our own first stage sets up the memory, and
`stub.S` does the rest of what boot0 would have done (`docs/booting-stock.md`). It brought stock 1.0.5 up to its menu and
login prompt on 2026-12-29.

1. `boot/build.sh`
2. `stock-fel/build.sh <folder>`, where the folder holds `u-boot.bin`, `monitor.bin`, `dtb.bin`, `soc-cfg.bin`, `scp.bin`
   and `boot0.bin` out of a backup of your own machine. Nothing here takes them out of a backup yet, and they are not
   part of this repository.
3. Copy `sunxi-fel.exe` into `out/stock-fel` and run `start.cmd` with the machine in FEL mode.

The offsets patched in `prepare.py` are those of stock 1.0.5.

Shutting stock down does not work after this start: its restart stalls, and the machine needs its power pulled. Nothing
takes control back from stock yet.
