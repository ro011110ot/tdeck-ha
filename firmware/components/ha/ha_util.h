/* Allocation helpers. Running out of memory in small allocations is fatal by design:
 * large inputs are limited before they are parsed. */
#pragma once

#include <stdlib.h>
#include <string.h>

static inline void *ha_grow(void *items, size_t count, size_t *capacity, size_t size)
{
    if (count < *capacity) {
        return items;
    }
    *capacity = *capacity ? *capacity * 2 : 8;
    items = realloc(items, *capacity * size);
    if (!items) {
        abort();
    }
    return items;
}

static inline char *ha_strdup(const char *text)
{
    if (!text) {
        return NULL;
    }
    size_t size = strlen(text) + 1;
    char *copy = malloc(size);
    if (!copy) {
        abort();
    }
    return memcpy(copy, text, size);
}
