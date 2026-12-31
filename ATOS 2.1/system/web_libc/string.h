/* string.h for BearSSL inside WEB.APP (no C library on ATOS): the few
   functions BearSSL uses, implemented in system/web_render.c */
#ifndef WEB_LIBC_STRING_H
#define WEB_LIBC_STRING_H
#include <stddef.h>
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
void *memset(void *d, int v, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
#endif
