#include "sb_map.h"

#include <stdlib.h>
#include <string.h>

unsigned long long sb_fnv1a64(const void *data, size_t n) {
    const unsigned char *p = data;
    unsigned long long h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

size_t sb_hash(sb_slice key) {
    /* 64-bit FNV-1a, folded to size_t */
    unsigned long long h = sb_fnv1a64(key.ptr, key.len);
    return (size_t)(h ^ (h >> 32));
}

static sb_map_slot *find(const sb_map *m, sb_slice key, size_t h) {
    size_t mask = m->cap - 1;
    for (size_t i = h & mask;; i = (i + 1) & mask) {
        sb_map_slot *s = &m->slots[i];
        if (!s->key) return s;
        if (s->hash == h && s->klen == key.len && (key.len == 0 || memcmp(s->key, key.ptr, key.len) == 0))
            return s;
    }
}

sb_map_slot *sb_map_get(const sb_map *m, sb_slice key) {
    if (m->cap == 0) return NULL;
    sb_map_slot *s = find(m, key, sb_hash(key));
    return s->key ? s : NULL;
}

static void grow(sb_map *m) {
    size_t old_cap = m->cap;
    sb_map_slot *old = m->slots;
    m->cap = old_cap ? old_cap * 2 : 16;
    m->slots = sb_xmalloc(m->cap * sizeof *m->slots);
    memset(m->slots, 0, m->cap * sizeof *m->slots);
    for (size_t i = 0; i < old_cap; i++) {
        if (!old[i].key) continue;
        size_t mask = m->cap - 1, j = old[i].hash & mask;
        while (m->slots[j].key) j = (j + 1) & mask;
        m->slots[j] = old[i];
    }
    free(old);
}

sb_map_slot *sb_map_put(sb_map *m, sb_slice key, int *inserted) {
    if ((m->count + 1) * 4 > m->cap * 3) grow(m);
    size_t h = sb_hash(key);
    sb_map_slot *s = find(m, key, h);
    if (s->key) {
        if (inserted) *inserted = 0;
        return s;
    }
    /* keys may be empty slices: keep a non-NULL marker pointer */
    s->key = key.ptr ? key.ptr : "";
    s->klen = key.len;
    s->hash = h;
    s->ptr = NULL;
    s->num = 0;
    m->count++;
    if (inserted) *inserted = 1;
    return s;
}

void sb_map_free(sb_map *m) {
    free(m->slots);
    m->slots = NULL;
    m->cap = m->count = 0;
}
