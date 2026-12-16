/* RAZ XD0007 firmware (N32G031: 64 KB flash, 8 KB SRAM). No bootloader: vectors at 0x08000000.
 * Stock RAM: .data 0x20000000..0x2000012B, .bss 0x2000012C..0x20000EA7 (top of it = stack, SP 0x20000EA8).
 * The stock image keeps no data in internal flash (the puff counter lives in the external SPI NOR). */
MEMORY
{
  APP  (rx)  : ORIGIN = 0x08000000, LENGTH = 0x10000
  RAMF (rwx) : ORIGIN = 0x20000000, LENGTH = 0x0EA8   /* stock firmware: .data/.bss/stack (fixed addresses) */
  RAMC (rwx) : ORIGIN = 0x20001000, LENGTH = 0x1000   /* new C code: .data/.bss */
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
