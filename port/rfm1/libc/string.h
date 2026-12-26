/* The browser build has no libc: what third_party asks of string.h, as port/rfm1/rfm1.c has it. */
#pragma once
#include <stddef.h>
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
