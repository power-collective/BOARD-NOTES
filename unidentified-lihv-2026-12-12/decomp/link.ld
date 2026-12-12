/* Unidentified LiHV board firmware image. No bootloader: the vector table is at 0x08000000.
 * 0x0800F000 is the config page (128 B record, written by the firmware) -- the app must end below it. */
MEMORY
{
  APP  (rx)  : ORIGIN = 0x08000000, LENGTH = 0xF000   /* up to 0x0800EFFF */
  RAMF (rwx) : ORIGIN = 0x20000000, LENGTH = 0x11B8   /* stock firmware: .data/.bss/stack (fixed addresses) */
  RAMC (rwx) : ORIGIN = 0x20001200, LENGTH = 0x0200   /* new C code: .data/.bss (equiv.py compares up to 0x20001400) */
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
ASSERT(__c_data_load + (__c_data_end - __c_data_start) <= 0x0800F000, "app overlaps config page")
