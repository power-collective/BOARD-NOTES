/* DXW-MN30 / PY32F030 — test whether the CORE can read the SDK-protected
 * region (flash pages 0-2, 0x08000000-0x080017FF) that the debugger sees as
 * all-zero.
 *
 * Config block layout (host-written, in RAM):
 *   +0x00  magic   0x5DA55DA5  (host sets; we clear on completion)
 *   +0x04  src     source address to read from
 *   +0x08  len     byte count
 *   +0x0C  dst     destination buffer (RAM)
 *   +0x10  status  0 = idle, 1 = running, 2 = done
 *
 * Copies src->dst with the CORE doing the loads, then bkpt.
 * If the core is also blocked, dst gets zeros and we learn that cleanly.
 */
#define CFG 0x20000C00u

void _start(void) __attribute__((naked, section(".text.start")));
void _start(void) {
    __asm__ volatile(
        ".syntax unified          \n"
        ".thumb                   \n"
        "ldr  r7, =0x20000C00      \n"
        "movs r0, #1               \n"
        "str  r0, [r7, #0x10]      \n"   /* status = running */
        "ldr  r1, [r7, #0x04]      \n"   /* src  */
        "ldr  r2, [r7, #0x08]      \n"   /* len  */
        "ldr  r3, [r7, #0x0C]      \n"   /* dst  */
        "movs r4, #0               \n"
        "1:                        \n"
        "cmp  r4, r2               \n"
        "bge  2f                   \n"
        "ldrb r5, [r1, r4]         \n"   /* CORE reads protected flash */
        "strb r5, [r3, r4]         \n"
        "adds r4, #1           \n"
        "b    1b                   \n"
        "2:                        \n"
        "movs r0, #2               \n"
        "str  r0, [r7, #0x10]      \n"   /* status = done */
        "bkpt #0                   \n"
        "b    .                    \n"
    );
}
