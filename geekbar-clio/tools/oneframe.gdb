set confirm off
set pagination off
set mem inaccessible-by-default off
target extended-remote /dev/cu.usbmodem1101
monitor swdp_scan
attach 1
printf "A_MODER=%08X A_IDR=%08X A_ODR=%08X B_MODER=%08X B_IDR=%08X B_ODR=%08X F_MODER=%08X F_IDR=%08X F_ODR=%08X CHSELR=%08X DR=%08X S1SR=%08X S2SR=%08X\n", *(unsigned int*)0x50000000, *(unsigned int*)0x50000010, *(unsigned int*)0x50000014, *(unsigned int*)0x50000400, *(unsigned int*)0x50000410, *(unsigned int*)0x50000414, *(unsigned int*)0x50001400, *(unsigned int*)0x50001410, *(unsigned int*)0x50001414, *(unsigned int*)0x40012428, *(unsigned int*)0x40012440, *(unsigned int*)0x40013008, *(unsigned int*)0x40003808
detach
