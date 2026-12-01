MEMORY { RAM (rwx) : ORIGIN = 0x20000B00, LENGTH = 0x100 }
SECTIONS { .text : { *(.text.start) *(.text*) *(.rodata*) } > RAM }
