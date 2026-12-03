/* Host stand-in: plain libc malloc. heap_caps_get_allocated_size maps to
 * malloc_usable_size so QuickJS's memory limit is enforced on the host
 * exactly like on the device (same accounting path). */
#pragma once
#include <stdlib.h>
#include <malloc.h>
#define MALLOC_CAP_DEFAULT 0
#define MALLOC_CAP_SPIRAM  1
static inline void *heap_caps_malloc(size_t n, unsigned caps) { (void)caps; return malloc(n); }
static inline void *heap_caps_calloc(size_t c, size_t n, unsigned caps) { (void)caps; return calloc(c, n); }
static inline void *heap_caps_realloc(void *p, size_t n, unsigned caps) { (void)caps; return realloc(p, n); }
static inline void  heap_caps_free(void *p) { free(p); }
static inline size_t heap_caps_get_allocated_size(void *p) { return malloc_usable_size(p); }
