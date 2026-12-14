/* common.h - small shared helpers: safe allocation, file reading, console input, timing. */
#ifndef COMMON_H
#define COMMON_H

#include <stddef.h>
#include <stdio.h>

void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t size);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);

/* High-resolution monotonic wall-clock timer in seconds (microsecond precision on Win/POSIX). */
double now_seconds(void);

/* Returns file size in bytes, or -1 if the file cannot be opened/measured. */
long probe_file_size(const char *path);
/* Reads a whole file into a NUL-terminated heap buffer (caller frees).
   Returns NULL if the file is missing/unreadable. *len_out receives the length. */
char *read_file(const char *path, size_t *len_out);

const char *base_name(const char *path);   /* part after last / or \ */
void trim(char *s);                        /* strip leading/trailing whitespace */
void strip_quotes(char *s);                /* strip matching outer quotes from pasted paths */

/* Console input. read_line: 1 = ok, 0 = EOF. Long lines are truncated safely. */
int read_line(const char *prompt, char *buf, size_t size);
/* read_int: 1 = valid, 0 = invalid, -1 = EOF. Empty input yields 'def' if def is
   within [lo,hi], otherwise counts as invalid. */
int read_int(const char *prompt, int lo, int hi, int def, int *out);

/* Writes s as a quoted CSV field (embedded quotes doubled). */
void fprint_csv_field(FILE *f, const char *s);

#endif
