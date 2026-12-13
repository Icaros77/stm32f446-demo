target extended-remote :3333
monitor reset halt
load
break main

openocd -f board/st_nucleo_f4.cfg -c "program cmake-build-firmware-debug/firmware.elf verify reset exit"