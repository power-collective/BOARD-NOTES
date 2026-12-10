/* Geekbar Clio Platinum battery-pod firmware image (PY32F030x8-class: 64 KB flash, 8 KB SRAM).
 * No bootloader: the vector table is at 0x08000000. 0x0800D000..0x0800FFFF is the stock NVM record
 * store (header + 94 x 128 B wear-levelled slots) -- the app must end below it.
 *
 * Stock SRAM (ARMCC scatter table at 0x08009254):
 *   0x20000000..0x200006F7  .data (0x6F8 B, RLE-compressed image at 0x08009274; the first 0xC0 B is
 *                           the vector table copy that main() points VTOR at)
 *   0x200006F8..0x20001B97  .bss + stack (0x14A0 B; the initial SP 0x20001B98 is the ZI limit, so
 *                           the Keil STACK area is the top of ZI)
 *   0x20001B98..0x20001FFF  never touched by stock code -> new C .data/.bss (RAMC, 1128 B) */
MEMORY
{
  APP  (rx)  : ORIGIN = 0x08000000, LENGTH = 0xD000   /* up to 0x0800CFFF */
  RAMF (rwx) : ORIGIN = 0x20000000, LENGTH = 0x1B98   /* stock firmware: .data/.bss/stack (fixed addresses) */
  RAMC (rwx) : ORIGIN = 0x20001B98, LENGTH = 0x0468   /* new C code: .data/.bss */
}
ENTRY(Reset_Handler)
SECTIONS
{
  .text : {
    KEEP(*(.text.fw))            /* stock image, must stay first: vectors at 0x08000000 */
    *(.text .text.*)
    *(.rodata .rodata.*)
    . = ALIGN(4);
  } > APP
  .data : {
    __c_data_start = .;
    *(.data .data.*)
    . = ALIGN(4);
    __c_data_end = .;
  } > RAMC AT > APP
  __c_data_load = LOADADDR(.data);
  .bss (NOLOAD) : {
    __c_bss_start = .;
    *(.bss .bss.* COMMON)
    . = ALIGN(4);
    __c_bss_end = .;
  } > RAMC
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) }
}
ASSERT(__c_data_load + (__c_data_end - __c_data_start) <= 0x0800D000, "app overlaps the NVM store")
