#ifndef TOOLB_CODEC_H
#define TOOLB_CODEC_H
#include <stddef.h>

/* Binary-to-text codecs (RFC 4648). Encoders write exactly the encoded
 * length; decoders take the text with any ignorable bytes already removed,
 * write at most the decoded maximum and may decode in place (out == in).
 * A decoder returns 0 and the length in *outn, or -1 for invalid text. */

/* base64, standard alphabet, '=' padding. */
size_t tb_base64_encoded_len(size_t n);
void tb_base64_encode(const unsigned char *in, size_t n, char *out);
size_t tb_base64_decoded_max(size_t n);
int tb_base64_decode(const char *in, size_t n, unsigned char *out, size_t *outn);

/* base32, RFC 4648 alphabet A-Z2-7, '=' padding to groups of 8. */
size_t tb_base32_encoded_len(size_t n);
void tb_base32_encode(const unsigned char *in, size_t n, char *out);
size_t tb_base32_decoded_max(size_t n);
int tb_base32_decode(const char *in, size_t n, unsigned char *out, size_t *outn);

/* Hexadecimal: lowercase on output, either case on input. */
size_t tb_hex_encoded_len(size_t n);
void tb_hex_encode(const unsigned char *in, size_t n, char *out);
size_t tb_hex_decoded_max(size_t n);
int tb_hex_decode(const char *in, size_t n, unsigned char *out, size_t *outn);

#endif
