/* Open-addressing hash map from borrowed byte keys to a pointer and a count. */
#ifndef SB_MAP_H
#define SB_MAP_H

#include <stddef.h>
#include "sb_buf.h"

typedef struct {
    const char *key; /* NULL: empty slot; borrowed, must outlive the map */
    size_t klen;
    size_t hash;
    void *ptr;
    size_t num;
} sb_map_slot;

typedef struct {
    sb_map_slot *slots;
    size_t cap; /* power of two or 0 */
    size_t count;
} sb_map;

/* FNV-1a 64 of n bytes (m3 section 2). */
unsigned long long sb_fnv1a64(const void *data, size_t n);
size_t sb_hash(sb_slice key);
/* The slot holding `key`, or NULL. */
sb_map_slot *sb_map_get(const sb_map *m, sb_slice key);
/* The slot holding `key`, inserted (ptr NULL, num 0) when absent; *inserted
 * says which. The key bytes are borrowed. */
sb_map_slot *sb_map_put(sb_map *m, sb_slice key, int *inserted);
void sb_map_free(sb_map *m);

#endif
