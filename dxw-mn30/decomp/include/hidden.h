/* hidden.h -- calling into the SDK-protected region 0x08000000..0x080017FF.
 *
 * That code is on the chip but not in the dump (FLASH_SDKR pages 0-2, data reads fault), so it cannot
 * be linked against by name. Call it at its fixed address through a function pointer:
 *     HCALL1(0x08000718, 35);                 // r0 = 35
 *     uint32_t v = HCALL1(0x08000C40, 12);
 * Named wrappers for each entry point are in the module headers once understood (tools/names.txt).
 * The division helpers are called this way too (gcc's libgcc is not linked), e.g. HID_UDIV(a, b). */
#ifndef HIDDEN_H
#define HIDDEN_H
#include <stdint.h>

typedef uint32_t (*hid0_t)(void);
typedef uint32_t (*hid1_t)(uint32_t);
typedef uint32_t (*hid2_t)(uint32_t, uint32_t);
typedef uint32_t (*hid3_t)(uint32_t, uint32_t, uint32_t);
typedef uint32_t (*hid4_t)(uint32_t, uint32_t, uint32_t, uint32_t);

#define HADDR(a)              ((a) | 1u)
#define HCALL0(a)             (((hid0_t)HADDR(a))())
#define HCALL1(a, x)          (((hid1_t)HADDR(a))((uint32_t)(x)))
#define HCALL2(a, x, y)       (((hid2_t)HADDR(a))((uint32_t)(x), (uint32_t)(y)))
#define HCALL3(a, x, y, z)    (((hid3_t)HADDR(a))((uint32_t)(x), (uint32_t)(y), (uint32_t)(z)))
#define HCALL4(a, x, y, z, w) (((hid4_t)HADDR(a))((uint32_t)(x), (uint32_t)(y), (uint32_t)(z), (uint32_t)(w)))

/* ARM C library helpers in the hidden region (behaviour confirmed from the call sites) */
#define HID_UDIV(a, b)        HCALL2(0x08000120u, (a), (b))      /* __aeabi_uidiv: r0 = a / b */
#define HID_MEMCPY(d, s, n)   HCALL3(0x08000148u, (d), (s), (n)) /* __aeabi_memcpy */

#endif
