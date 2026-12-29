#ifndef TOOLB_FSX_H
#define TOOLB_FSX_H
#include <stddef.h>
#include <sys/stat.h>
#include <sys/types.h>

/* File status helpers (spec/standard.md section 1). Includers define
 * _POSIX_C_SOURCE first. */

/* "regular file", "directory", "symbolic link", "fifo" or "other". */
const char *tb_fs_type_name(mode_t mode);
/* Type letter and rwxrwxrwx into out (11 bytes, NUL-terminated). */
void tb_fs_mode_string(mode_t mode, char out[11]);
/* parent + "/" + name ("/" omitted if parent ends in one); malloc'd. */
char *tb_fs_child(const char *parent, const char *name);
/* lstat (or stat if follow) that prints the file diagnostic on failure;
 * 0 or -1. */
int tb_fs_stat_report(const char *path, struct stat *st, int follow);
/* Target of a symbolic link, malloc'd; NULL with errno on failure. */
char *tb_fs_readlink(const char *path);

/* Directory entries without "." and "..", sorted by unsigned bytes. */
typedef struct {
  char **names;
  size_t count;
} tb_fs_list;
/* 0, or -1 with errno. */
int tb_fs_list_dir(const char *path, tb_fs_list *out);
/* Same, printing the file diagnostic for path on failure. */
int tb_fs_list_dir_report(const char *path, tb_fs_list *out);
void tb_fs_list_free(tb_fs_list *l);

/* ---- full tier: paths, modes, copying and removal (spec/full.md) ---- */

/* The current directory (getcwd), malloc'd; NULL with errno. */
char *tb_fs_getcwd(void);

/* Last component of path after removing trailing slashes ("/" for a path
 * of slashes only, "" for ""); malloc'd. */
char *tb_fs_last_component(const char *path);

/* 1 if path names a directory after following symbolic links. */
int tb_fs_is_dir(const char *path);

/* The canonical absolute path (Python os.path.realpath semantics). strict:
 * every component must exist (lstat errors, ENOTDIR for a non-directory
 * followed by more components, ELOOP for loops) and NULL is returned with
 * *err set. Not strict: missing parts are appended as written. malloc'd. */
char *tb_fs_realpath(const char *path, int strict, int *err);

/* Mode operands (spec/full.md section 1). */
typedef struct {
  mode_t who;
  int op; /* '+', '-' or '=' */
  unsigned perms; /* bit 0 r, 1 w, 2 x, 3 X */
} tb_fs_mode_clause;

typedef struct {
  int octal;
  mode_t value;
  size_t count;
  tb_fs_mode_clause *clauses;
} tb_fs_mode;

/* 0, or -1 when s is not a mode operand. */
int tb_fs_parse_mode(const char *s, tb_fs_mode *m);
/* The new permission bits for a file with permission bits cur. */
mode_t tb_fs_apply_mode(const tb_fs_mode *m, mode_t cur, int isdir);
void tb_fs_mode_free(tb_fs_mode *m);

/* write(2) until done, retrying EINTR; 0 or -1 with errno. */
int tb_fs_write_all(int fd, const void *p, size_t n);
/* Whole contents of path into *data (malloc'd) and *n; 0 or -1 with errno. */
int tb_fs_read_file(const char *path, char **data, size_t *n);
/* Creates or truncates name (0666) and writes p; prints the file diagnostic
 * for name on failure. 0 or -1. */
int tb_fs_put_file(const char *name, const void *p, size_t n);

/* Destination rules (spec/full.md section 1) for operands ops[0..n-1]:
 * returns n-1 malloc'd destinations for the sources ops[0..n-2], or NULL
 * after printing the diagnostic (the command exits 2). */
char **tb_fs_dest_pairs(int n, char **ops);
void tb_fs_dest_free(char **dests, int n);

/* Copies src to dst as cp (rec: -r, keep: -p). Returns 0, or -1 when a
 * diagnostic was printed. */
int tb_fs_copy(const char *src, const char *dst, int rec, int keep);

/* Removes the directory tree path depth first without following symbolic
 * links; force ignores entries that vanish. 0, or -1 when a diagnostic was
 * printed. */
int tb_fs_remove_tree(const char *path, int force);

#endif
