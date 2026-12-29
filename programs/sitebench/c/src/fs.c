#define _POSIX_C_SOURCE 200809L
#include "sb_fs.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

void sb_strlist_push(sb_strlist *l, char *owned) {
    if (l->count == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 16;
        l->items = sb_xrealloc(l->items, l->cap * sizeof *l->items);
    }
    l->items[l->count++] = owned;
}

static int cmp_bytes(const void *a, const void *b) {
    /* strcmp compares as unsigned char, which is the required order */
    return strcmp(*(char *const *)a, *(char *const *)b);
}

void sb_strlist_sort(sb_strlist *l) {
    if (l->count > 1) qsort(l->items, l->count, sizeof *l->items, cmp_bytes);
}

void sb_strlist_free(sb_strlist *l) {
    for (size_t i = 0; i < l->count; i++) free(l->items[i]);
    free(l->items);
    l->items = NULL;
    l->count = l->cap = 0;
}

char *sb_path_join(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    char *p = sb_xmalloc(la + lb + 2);
    memcpy(p, a, la);
    p[la] = '/';
    memcpy(p + la + 1, b, lb + 1);
    return p;
}

int sb_is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int sb_lstat_is_dir(const char *path) {
    struct stat st;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int sb_lstat_is_file(const char *path) {
    struct stat st;
    return lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int ends_with(const char *name, const char *suffix) {
    size_t n = strlen(name), m = strlen(suffix);
    return n >= m && memcmp(name + n - m, suffix, m) == 0;
}

int sb_list_files(const char *dir, const char *suffix, sb_strlist *out) {
    DIR *d = opendir(dir);
    if (!d) return -1;
    int rc = 0;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            if (errno != 0) rc = -1;
            break;
        }
        if (!ends_with(e->d_name, suffix)) continue;
        char *abs = sb_path_join(dir, e->d_name);
        struct stat st;
        int st_rc = lstat(abs, &st);
        free(abs);
        if (st_rc != 0) {
            rc = -1;
            break;
        }
        if (S_ISREG(st.st_mode)) sb_strlist_push(out, sb_xstrdup(e->d_name));
    }
    closedir(d);
    return rc;
}

int sb_read_file(const char *path, sb_buf *out) {
    sb_buf_clear(out);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char chunk[65536];
    size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) sb_buf_push(out, chunk, n);
    int bad = ferror(f);
    if (fclose(f) != 0) bad = 1;
    sb_buf_reserve(out, 0); /* data non-NULL even for empty files */
    out->data[out->len] = '\0';
    return bad ? -1 : 0;
}

static int ends_with_md(const char *name) { return ends_with(name, ".md"); }

int sb_discover(const char *src, const char *rel, sb_strlist *out, char **err_rel) {
    char *abs = sb_path_join(src, rel);
    DIR *d = opendir(abs);
    if (!d) {
        free(abs);
        *err_rel = sb_xstrdup(rel);
        return -1;
    }
    int rc = 0;
    struct dirent *e;
    for (;;) {
        errno = 0;
        e = readdir(d);
        if (!e) {
            if (errno != 0) {
                *err_rel = sb_xstrdup(rel);
                rc = -1;
            }
            break;
        }
        const char *name = e->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;
        char *child_abs = sb_path_join(abs, name);
        char *child_rel = sb_path_join(rel, name);
        struct stat st;
        if (lstat(child_abs, &st) != 0) {
            *err_rel = child_rel;
            free(child_abs);
            rc = -1;
            break;
        }
        if (S_ISDIR(st.st_mode)) {
            rc = sb_discover(src, child_rel, out, err_rel);
            free(child_rel);
        } else if (S_ISREG(st.st_mode) && ends_with_md(name)) {
            sb_strlist_push(out, child_rel);
        } else {
            free(child_rel); /* symlinks, other files */
        }
        free(child_abs);
        if (rc != 0) break;
    }
    closedir(d);
    free(abs);
    return rc;
}

int sb_mkdir_p(const char *path) {
    char *tmp = sb_xstrdup(path);
    size_t n = strlen(tmp);
    for (size_t i = 1; i <= n; i++) {
        if (tmp[i] == '/' || tmp[i] == '\0') {
            char saved = tmp[i];
            tmp[i] = '\0';
            if (mkdir(tmp, 0777) != 0 && errno != EEXIST) {
                free(tmp);
                return -1;
            }
            tmp[i] = saved;
        }
    }
    free(tmp);
    return sb_is_dir(path) ? 0 : -1;
}

int sb_write_file(const char *path, const char *data, size_t len) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t w = len ? fwrite(data, 1, len, f) : 0;
    int rc = fclose(f);
    return (w == len && rc == 0) ? 0 : -1;
}
