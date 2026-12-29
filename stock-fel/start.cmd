@echo off
rem Start the stock system over FEL. Connect HDMI first and put the machine in FEL mode.
rem Nothing here writes to the NAND, but stock then runs as it always does and writes to it as usual.
rem Stock's shutdown is a restart, and after this start it stalls: pull the power to get the machine back.
cd /d "%~dp0"
rem 0x07000114 tells the stub to start stock; 0x4a0004e9 = 1 tells stock's U-Boot that a monitor is there
sunxi-fel.exe -v writel 0x07000108 0x0000000f writel 0x07000114 0x4b4f5453 uboot u-boot-stock-fel.bin write 0x50000000 stock-u-boot.bin write 0x50100000 monitor-nodma.bin write 0x4a200000 stock-dtb.bin write 0x4a300000 soc-cfg.bin write 0x50200000 scp-sram.bin write 0x48100000 scp-dram.bin write 0x4a000000 stock-u-boot.bin writel 0x4a0004e8 0x00000100
if errorlevel 1 (echo. & echo It did not start. Is the machine in FEL mode?) else (echo. & echo Started. Look at the machine's screen.)
pause
