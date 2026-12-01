.syntax unified
.cpu cortex-m0plus
.thumb
.global _start
@ Standalone SPI-NOR reader for the LOST BAR (CMS32L032).
@ Params patched into the literal pool:
@   ADDR   = 24-bit flash address
@   LEN    = byte count
@   DST    = SRAM destination
@ VERIFIED on hardware: group +0x70 = SET, group +0x80 = CLEAR.
@ Firmware's reader (0x4D72) asserts with  PD5 -> +0x70 (HIGH) and PC2 -> +0x80 (LOW)
@                        and releases with PD5 -> +0x80 (LOW)  and PC2 -> +0x70 (HIGH)
@ So BOTH pins must be driven, and PC2 is active-LOW chip select.
@ SPI: flag 0x40006020 (clear, then poll non-zero), data 0x40041542
_start:
    ldr  r4, =ADDRV            @ r4 = flash address
    ldr  r5, =LENV             @ r5 = remaining bytes
    ldr  r6, =DSTV             @ r6 = destination
    ldr  r7, =0x40006020       @ done flag
    ldr  r3, =0x40041542       @ SPI data

    movs r0, #0x20
    ldr  r1, =0x40040073
    strb r0, [r1]              @ PD5 HIGH  (+0x70 = SET)
    movs r0, #4
    ldr  r1, =0x40040082
    strb r0, [r1]              @ PC2 LOW   (+0x80 = CLEAR)  = CS asserted

    movs r0, #3
    bl   txb                   @ opcode 0x03 READ
    lsrs r0, r4, #16
    bl   txb                   @ addr[23:16]
    lsrs r0, r4, #8
    uxtb r0, r0
    bl   txb                   @ addr[15:8]
    uxtb r0, r4
    bl   txb                   @ addr[7:0]

rdloop:
    cmp  r5, #0
    beq  done
    movs r0, #0xff
    bl   txb                   @ clock out a dummy, data lands in the SDR
    ldrb r0, [r3]              @ read received byte
    strb r0, [r6]
    adds r6, #1
    subs r5, #1
    b    rdloop

done:
    movs r0, #0x20
    ldr  r1, =0x40040083
    strb r0, [r1]              @ PD5 LOW   (+0x80 = CLEAR)
    movs r0, #4
    ldr  r1, =0x40040072
    strb r0, [r1]              @ PC2 HIGH  (+0x70 = SET)    = CS released
spin:
    b    spin

txb:
    movs r2, #0
    strb r2, [r7]              @ clear done flag
    strb r0, [r3]              @ write byte -> starts transfer
1:  ldrb r2, [r7]
    cmp  r2, #0
    beq  1b                    @ wait for done
    bx   lr

.align 2
ADDRV:  .word 0x00000000
LENV:   .word 0x00000100
DSTV:   .word 0x20000400
