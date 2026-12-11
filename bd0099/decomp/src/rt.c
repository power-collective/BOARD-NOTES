/*
 * rt.c -- what gcc-compiled code needs from a C runtime. The stock ARMCC helpers stay in fw.S
 * under their own names (__rt_uidivmod etc.); C code gets libgcc's division instead.
 * memset() is the stock one at 0x0800117E.
 */
#include <stddef.h>
void __aeabi_memcpy(void *dst, const void *src, size_t n);

void *memcpy(void *dst, const void *src, size_t n)
{
    __aeabi_memcpy(dst, src, n);
    return dst;
}
