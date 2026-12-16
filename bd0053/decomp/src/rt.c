/*
 * rt.c -- what gcc-compiled code needs from a C runtime. The stock ARMCC helpers stay in fw.S
 * under their own names (__rt_uidivmod etc.); C code gets libgcc's division instead.
 * memcpy/memset forward to the stock __aeabi_memcpy (0x08000148) / __aeabi_memset (0x0800016C).
 */
#include <stddef.h>
void __aeabi_memcpy(void *dst, const void *src, size_t n);
void __aeabi_memset(void *dst, size_t n, int c);

void *memcpy(void *dst, const void *src, size_t n)
{
    __aeabi_memcpy(dst, src, n);
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    __aeabi_memset(dst, n, c);
    return dst;
}
