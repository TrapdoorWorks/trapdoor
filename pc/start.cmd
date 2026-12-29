@echo off
rem Start trapdoor on THE A1200 over FEL. Nothing is written to the NAND; unplug the power to get the machine back.
rem Connect HDMI first and put the machine in FEL mode.
cd /d "%~dp0"
"%~dp0sunxi-fel.exe" -v -p uboot u-boot-fel.bin write 0x45000000 trapdoor.bin write 0x43100000 uEnv.txt
if errorlevel 1 (echo. & echo It did not start. Is the machine in FEL mode?) else (echo. & echo Started. Look at the machine's screen.)
pause
