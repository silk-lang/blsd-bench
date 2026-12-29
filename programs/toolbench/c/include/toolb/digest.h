#ifndef TOOLB_DIGEST_H
#define TOOLB_DIGEST_H
#include <stddef.h>
#include <stdint.h>

/* Incremental checksums: init, update with any chunking, final. */

/* POSIX cksum: CRC-32 polynomial 0x04C11DB7, MSB first, the byte count
 * appended least significant byte first, result complemented. */
typedef struct {
  uint32_t crc;
  uint64_t len;
} tb_cksum_ctx;

void tb_cksum_init(tb_cksum_ctx *c);
void tb_cksum_update(tb_cksum_ctx *c, const void *p, size_t n);
uint32_t tb_cksum_final(const tb_cksum_ctx *c);


/* zlib CRC-32: reflected polynomial 0xEDB88320, initial and final XOR
 * 0xFFFFFFFF. Start with crc = 0 and chain updates. */
uint32_t tb_crc32_update(uint32_t crc, const void *p, size_t n);

/* BSD sum (16-bit rotating checksum) and System V sum (byte sum mod 2^32
 * folded to 16 bits by tb_sysv_final). Start both at 0. */
uint32_t tb_bsd_sum_update(uint32_t c, const void *p, size_t n);
uint32_t tb_sysv_sum_update(uint32_t s, const void *p, size_t n);
uint32_t tb_sysv_final(uint32_t s);

/* Cryptographic hashes behind one interface. */
typedef struct {
  uint32_t h[5];
  uint64_t len;
  unsigned char buf[64];
  size_t fill;
} tb_md_ctx32; /* MD5 (h[0..3]) and SHA-1 */

typedef struct {
  uint32_t h[8];
  uint64_t len;
  unsigned char buf[64];
  size_t fill;
} tb_sha256_ctx;

typedef struct {
  uint64_t h[8];
  uint64_t len; /* bytes; inputs stay far below 2^61 */
  unsigned char buf[128];
  size_t fill;
} tb_sha512_ctx;

typedef struct {
  uint64_t h[8];
  uint64_t t; /* bytes compressed so far */
  unsigned char buf[128];
  size_t fill;
} tb_blake2b_ctx;

typedef union {
  tb_md_ctx32 md;
  tb_sha256_ctx sha256;
  tb_sha512_ctx sha512;
  tb_blake2b_ctx blake2b;
} tb_hash_ctx;

typedef struct {
  const char *name;
  size_t size; /* digest length in bytes */
  void (*init)(tb_hash_ctx *c);
  void (*update)(tb_hash_ctx *c, const void *p, size_t n);
  void (*final)(tb_hash_ctx *c, unsigned char *out);
} tb_hash_alg;

extern const tb_hash_alg tb_hash_md5;     /* RFC 1321 */
extern const tb_hash_alg tb_hash_sha1;    /* FIPS 180-4 */
extern const tb_hash_alg tb_hash_sha256;  /* FIPS 180-4 */
extern const tb_hash_alg tb_hash_sha512;  /* FIPS 180-4 */
extern const tb_hash_alg tb_hash_blake2b; /* RFC 7693, 64-byte digest, no key */

#endif
