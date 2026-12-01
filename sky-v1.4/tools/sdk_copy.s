.syntax unified
.cpu cortex-m0plus
.thumb
.global _start
_start:
    ldr r0, =0x08000100     @ src (patched)
    ldr r1, =0x20000200     @ dst (patched)
    ldr r2, =64             @ words (patched)
1:  ldr r3, [r0]
    str r3, [r1]
    adds r0, #4
    adds r1, #4
    subs r2, #1
    bne 1b
2:  b 2b
