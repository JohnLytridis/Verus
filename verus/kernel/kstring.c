#include "kstring.h"

/* rep movs/stos are immune to the compiler turning these loops back into calls
 * to themselves at higher optimisation levels. */

void *memcpy(void *dst, const void *src, size_t n) {
    void *ret = dst;
    __asm__ volatile ("cld; rep movsb" : "+D"(dst), "+S"(src), "+c"(n) : : "memory");
    return ret;
}

void *memmove(void *dst, const void *src, size_t n) {
    void *ret = dst;
    if ((unsigned char *)dst <= (unsigned char *)src ||
        (unsigned char *)dst >= (unsigned char *)src + n) {
        __asm__ volatile ("cld; rep movsb" : "+D"(dst), "+S"(src), "+c"(n) : : "memory");
    } else {                                    /* overlapping, copy backwards */
        dst = (unsigned char *)dst + n - 1;
        src = (const unsigned char *)src + n - 1;
        __asm__ volatile ("std; rep movsb; cld" : "+D"(dst), "+S"(src), "+c"(n) : : "memory");
    }
    return ret;
}

void *memset(void *dst, int c, size_t n) {
    void *ret = dst;
    __asm__ volatile ("cld; rep stosb" : "+D"(dst), "+c"(n) : "a"(c) : "memory");
    return ret;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *p = a, *q = b;
    for (size_t i = 0; i < n; i++)
        if (p[i] != q[i]) return p[i] < q[i] ? -1 : 1;
    return 0;
}

size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
