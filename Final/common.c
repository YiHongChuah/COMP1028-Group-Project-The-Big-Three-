#define _POSIX_C_SOURCE 200809L   /* for clock_gettime under strict -std=c11 */
#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include "common.h"

#define MAX_FILE_BYTES (256L * 1024L * 1024L)  /* refuse absurd sizes (e.g. directories) */

static void die_oom(void)
{
    fprintf(stderr, "Fatal error: out of memory.\n");
    exit(EXIT_FAILURE);
}

void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) die_oom();
    return p;
}

void *xcalloc(size_t n, size_t size)
{
    void *p = calloc(n ? n : 1, size ? size : 1);
    if (!p) die_oom();
    return p;
}

void *xrealloc(void *p, size_t n)
{
    void *q = realloc(p, n ? n : 1);
    if (!q) die_oom();
    return q;
}

char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = xmalloc(n);
    memcpy(p, s, n);
    return p;
}

double now_seconds(void)
{
#ifdef _WIN32
    static LARGE_INTEGER freq;
    LARGE_INTEGER counter;
    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)freq.QuadPart;
#elif defined(CLOCK_MONOTONIC)
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
    return (double)clock() / (double)CLOCKS_PER_SEC;
#else
    return (double)clock() / (double)CLOCKS_PER_SEC;
#endif
}

long probe_file_size(const char *path)
{
    FILE *f = fopen(path, "rb");
    long sz;
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    sz = ftell(f);
    fclose(f);
    if (sz < 0 || sz > MAX_FILE_BYTES) return -1;
    return sz;
}

char *read_file(const char *path, size_t *len_out)
{
    FILE *f = fopen(path, "rb");
    long sz;
    char *buf;
    size_t n;

    if (len_out) *len_out = 0;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    sz = ftell(f);
    if (sz < 0 || sz > MAX_FILE_BYTES || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    buf = xmalloc((size_t)sz + 1);
    n = fread(buf, 1, (size_t)sz, f);
    if (ferror(f)) { free(buf); fclose(f); return NULL; }
    buf[n] = '\0';
    fclose(f);
    if (len_out) *len_out = n;
    return buf;
}

const char *base_name(const char *path)
{
    const char *p = path, *last = path;
    for (; *p; p++)
        if (*p == '/' || *p == '\\') last = p + 1;
    return last;
}

void trim(char *s)
{
    size_t n = strlen(s), start = 0;
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    while (s[start] && isspace((unsigned char)s[start])) start++;
    if (start > 0) memmove(s, s + start, strlen(s + start) + 1);
}

void strip_quotes(char *s)
{
    size_t n = strlen(s);
    if (n >= 2 && ((s[0] == '"' && s[n - 1] == '"') || (s[0] == '\'' && s[n - 1] == '\''))) {
        memmove(s, s + 1, n - 2);
        s[n - 2] = '\0';
        trim(s);
    }
}

int read_line(const char *prompt, char *buf, size_t size)
{
    fputs(prompt, stdout);
    fflush(stdout);
    if (!fgets(buf, (int)size, stdin)) return 0;
    if (!strchr(buf, '\n')) {            /* line longer than buffer: discard the rest */
        int c;
        while ((c = getchar()) != '\n' && c != EOF) { }
    }
    buf[strcspn(buf, "\r\n")] = '\0';
    trim(buf);
    return 1;
}

int read_int(const char *prompt, int lo, int hi, int def, int *out)
{
    char line[64], *end;
    long v;
    if (!read_line(prompt, line, sizeof line)) return -1;
    if (line[0] == '\0') {
        if (def >= lo && def <= hi) { *out = def; return 1; }
        return 0;
    }
    errno = 0;
    v = strtol(line, &end, 10);
    if (errno != 0 || *end != '\0' || v < lo || v > hi) return 0;
    *out = (int)v;
    return 1;
}

void fprint_csv_field(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"') fputc('"', f);
        fputc(*s, f);
    }
    fputc('"', f);
}
