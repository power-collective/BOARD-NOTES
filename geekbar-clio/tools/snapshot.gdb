set confirm off
set mem inaccessible-by-default off
target extended-remote /dev/cu.usbmodem1101
monitor swdp_scan
attach 1
monitor halt
echo \n=== RCC (AHBENR 0x14, APBENR1 0x18, APBENR2 0x1C, IOPENR 0x34) ===\n
x/1xw 0x40021014
x/1xw 0x40021018
x/1xw 0x4002101C
x/1xw 0x40021034
echo \n=== GPIOA 0x50000000 (MODER OTYPER OSPEEDR PUPDR IDR ODR) ===\n
x/6xw 0x50000000
echo \n=== GPIOA AFRL/AFRH ===\n
x/2xw 0x50000020
echo \n=== GPIOB 0x50000400 ===\n
x/6xw 0x50000400
x/2xw 0x50000420
echo \n=== GPIOF 0x50001400 ===\n
x/6xw 0x50001400
x/2xw 0x50001420
echo \n=== SPI1 0x40013000 (CR1 CR2 SR DR) ===\n
x/4xw 0x40013000
echo \n=== SPI2 0x40003800 ===\n
x/4xw 0x40003800
echo \n=== USART2 0x40004400 (CR1 CR2 CR3 BRR) ===\n
x/4xw 0x40004400
echo \n=== USART2 ISR/RDR/TDR (0x1C,0x24,0x28) ===\n
x/1xw 0x4000441C
x/1xw 0x40004424
x/1xw 0x40004428
echo \n=== ADC 0x40012400 (ISR IER CR CFGR1 CFGR2 SMPR) ===\n
x/6xw 0x40012400
echo \n=== ADC CHSELR 0x28, DR 0x40 ===\n
x/1xw 0x40012428
x/1xw 0x40012440
echo \n=== TIM14 0x40014400 / TIM15 0x40014800 (CR1 .. ) ===\n
x/1xw 0x40014400
x/1xw 0x40014800
echo \n=== IWDG 0x40003000 ===\n
x/4xw 0x40003000
