#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 0
static inline void *heap_caps_calloc(size_t n, size_t sz, unsigned int caps) {
    (void)caps;
    return calloc(n, sz);
}
