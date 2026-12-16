/* DXW-MN30 B V1.3 (PY32F030): readable firmware region, PINNED at its stock addresses.
 *   0x08000000..0x080017FF  SDK-protected (pages 0-2): vectors, C startup, library and part of the
 *                           main loop. Not in the dump, never written by this build.
 *   0x08001800..0x08005A9B  src/fw.S (this build), every byte at its stock address
 *   0x08005A9C..0x08005FEF  erased in stock: free space (FREE_END below)
 *   0x08005FF0              stock word 0x4ABC1B00 (meaning unknown; kept, see README)
 * RAM: 2 KB. Stock .data 0x20000000..0x2000019B, .bss + stack 0x2000019C..0x200006CF (SP 0x200006D0).
 *      0x200006D0..0x200007EF (288 bytes) is unused by stock: new C variables go there.
 *      0x200007F0..0x200007FF holds stock variables outside .data/.bss. */
MEMORY
{
  FW   (rx)  : ORIGIN = 0x08001800, LENGTH = 0x08005A9C - 0x08001800
  FREE (rx)  : ORIGIN = 0x08005A9C, LENGTH = 0x08005FF0 - 0x08005A9C
  RAMC (rwx) : ORIGIN = 0x200006D0, LENGTH = 0x120   /* 0x200007F0.. is used by stock */
}
SECTIONS
{
  .text.fw 0x08001800 : { KEEP(*(.text.fw)) } > FW
  INCLUDE holes.ld
  .text.free : { *(.text .text.* .rodata .rodata.*) . = ALIGN(4); } > FREE
  .data : { __c_data_start = .; *(.data .data.*) . = ALIGN(4); __c_data_end = .; } > RAMC AT > FREE
  __c_data_load = LOADADDR(.data);
  .bss (NOLOAD) : { __c_bss_start = .; *(.bss .bss.* COMMON) . = ALIGN(4); __c_bss_end = .; } > RAMC
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) }
}
