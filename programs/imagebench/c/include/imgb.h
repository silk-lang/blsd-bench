/* imgb, the C port of Imagebench (spec/m1.md, spec/m2.md, spec/m3.md). */
#ifndef IMGB_H
#define IMGB_H

#include <stddef.h>
#include <stdint.h>

#define IMGB_MAX_DIM 16384u
#define IMGB_MAX_AREA 64000000u

/* Luma coefficients shared by the portable and vector kernels (spec/m1.md). */
#define GRAY_R 77u
#define GRAY_G 150u
#define GRAY_B 29u

enum { EXIT_USAGE = 2, EXIT_INPUT = 3, EXIT_IO = 4, EXIT_UNSUPPORTED = 5, EXIT_GUARD = 6 };

/* The shared image-view API: interleaved RGBA8, `stride` bytes per row. */
typedef struct ImgView {
    uint8_t *data;
    uint32_t width;
    uint32_t height;
    size_t stride;
} ImgView;

static inline uint8_t *img_row(const ImgView *v, uint32_t y) { return v->data + (size_t)y * v->stride; }

/* One resize tap pair for an output coordinate (spec/m2.md). */
typedef struct AxisTap {
    uint32_t i0, i1, w0, w1;
} AxisTap;

/* Portable kernels (kernels.c): ordinary loops only. */
void k_gray(const ImgView *src, const ImgView *dst);
void k_composite(const ImgView *bg, const ImgView *fg, const ImgView *dst);
void k_blur(const ImgView *src, uint16_t *tmp, const ImgView *dst);
void k_histogram(const ImgView *src, uint32_t counts[256]);
void k_copy(const ImgView *src, const ImgView *dst);
void k_resize_table(uint32_t s, uint32_t d, AxisTap *t);
void k_resize(const ImgView *src, const AxisTap *xt, const AxisTap *yt, const ImgView *dst);
void k_transpose(const ImgView *src, const ImgView *dst);

/* Vector kernels (vector.c). v_kernel_name() is NULL when this build has
 * no vector implementation for op (then every v_* is unavailable). */
const char *v_kernel_name(const char *op);
void v_gray(const ImgView *src, const ImgView *dst);
void v_composite(const ImgView *bg, const ImgView *fg, const ImgView *dst);
void v_blur(const ImgView *src, uint16_t *tmp, const ImgView *dst);

/* PAM files (pam.c). */
typedef struct Image {
    uint8_t *file;   /* whole file as read */
    size_t file_len;
    ImgView view;    /* pixels inside `file` */
} Image;

/* Reads and validates path; on failure writes the diagnostic and returns
 * the exit code, else 0. */
int pam_read(const char *path, Image *out);
int pam_write(const char *path, const ImgView *v);
int write_all(const char *path, const uint8_t *a, size_t alen, const uint8_t *b, size_t blen);

/* Diagnostics (pam.c). */
int fail_usage(const char *msg, const char *arg);
int fail_input(const char *path, const char *msg);
int fail_io(const char *path, const char *what);
int fail_memory(void);

uint64_t monotonic_ns(void);

#endif
