/*
 * rt.c -- what gcc-compiled code needs from a C runtime. The stock ARMCC helpers stay in fw.S
 * under their own names (__rt_uidivmod etc.); C code gets libgcc's division instead.
 * memcpy forwards to the stock __aeabi_memcpy (0x08000144). memset needs nothing here: the stock
 * image already contains an ANSI memset(dst, c, n) at 0x0800017A (symbol `memset` in fw.S).
 */
#include <stddef.h>
void __aeabi_memcpy(void *dst, const void *src, size_t n);

void *memcpy(void *dst, const void *src, size_t n)
{
    __aeabi_memcpy(dst, src, n);
    return dst;
}
