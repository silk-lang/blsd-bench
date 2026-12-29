// glibc diagnostic pass only. No timings collected with interposition.
#include <stdio.h>
#include <stdlib.h>
extern void *__libc_malloc(size_t), *__libc_calloc(size_t, size_t),
    *__libc_realloc(void *, size_t), *__libc_memalign(size_t, size_t);
static unsigned long calls, bytes;
static void *count(void *p, size_t n) {
  if (p) {
    __atomic_fetch_add(&calls, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&bytes, n, __ATOMIC_RELAXED);
  }
  return p;
}
void *malloc(size_t n) { return count(__libc_malloc(n), n); }
void *calloc(size_t a, size_t b) { return count(__libc_calloc(a, b), a * b); }
void *realloc(void *p, size_t n) { return count(__libc_realloc(p, n), n); }
void *aligned_alloc(size_t a, size_t n) {
  return count(__libc_memalign(a, n), n);
}
int posix_memalign(void **p, size_t a, size_t n) {
  if (a < sizeof(void *) || (a & (a - 1)))
    return 22;
  void *q = aligned_alloc(a, n);
  if (!q)
    return 12;
  *p = q;
  return 0;
}
__attribute__((destructor)) static void finish(void) {
  unsigned long c = calls, b = bytes;
  fprintf(stderr, "alloc %lu %lu\n", c, b);
}
