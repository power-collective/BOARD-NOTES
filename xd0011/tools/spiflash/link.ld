MEMORY { RAM (rwx) : ORIGIN = 0x20001000, LENGTH = 0x400 }
SECTIONS {
  .text : { *(.text.start) *(.text*) *(.rodata*) } > RAM
  /DISCARD/ : { *(.ARM.exidx*) *(.comment) }
}
ENTRY(_start)
