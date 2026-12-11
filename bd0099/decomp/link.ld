/* XF0013MB application image. The stock bootloader (0x08000000-0x08000FFF) jumps to
 * the vector table at 0x08001000. 0x0800F000 is the config page (usage counter) --
 * the app must end below it. */
MEMORY
{
  APP  (rx)  : ORIGIN = 0x08001000, LENGTH = 0xE000   /* up to 0x0800EFFF */
  RAMF (rwx) : ORIGIN = 0x20000000, LENGTH = 0x07A8   /* stock firmware: .data/.bss/stack (fixed addresses) */
  RAMC (rwx) : ORIGIN = 0x20000800, LENGTH = 0x0800   /* new C code: .data/.bss (PY32F030x8 = 8 KB SRAM; x6 = 4 KB) */
}
ENTRY(Reset_Handler)
SECTIONS
{
  .text : {
    KEEP(*(.text.fw))            /* stock image, must stay first: vectors at 0x08001000 */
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
