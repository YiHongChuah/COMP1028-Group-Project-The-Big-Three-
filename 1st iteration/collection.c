#define _POSIX_C_SOURCE 200809L   /* for opendir/readdir under strict -std=c11 */ 

#include <ctype.h> 

#include <stdlib.h> 

#include <string.h> 

#include <time.h> 

#ifdef _WIN32 

#include <windows.h> 

#else 

#include <dirent.h> 

#endif 

#include "common.h" 

#include "collection.h" 

#include "tokenizer.h" 

 

#define INDEX_BUCKETS 131072u 

 

void collection_init(Collection *c) 

{ 

    c->docs = NULL; 

    c->count = c->cap = 0; 

} 

 

void collection_free(Collection *c) 

{ 

    int i; 

    for (i = 0; i < c->count; i++) free(c->docs[i].path); 

    free(c->docs); 

    collection_init(c); 

} 

 

void collection_add_raw(Collection *c, const char *path, long bytes, long total, long unique) 

{ 

    Doc *d; 

    if (c->count == c->cap) { 

        c->cap = c->cap ? c->cap * 2 : 64; 

        c->docs = xrealloc(c->docs, (size_t)c->cap * sizeof(Doc)); 

    } 

    d = &c->docs[c->count++]; 

    d->path = xstrdup(path); 

    d->name = base_name(d->path); 

    d->bytes = bytes; 

    d->total_terms = total; 

    d->unique_terms = unique; 

} 

 

int collection_add(Collection *c, const char *path) 

{ 

    long sz = probe_file_size(path); 

    if (sz < 0) { 

        fprintf(stderr, "Warning: skipping missing/unreadable file '%s'\n", path); 

        return 0; 

    } 

    collection_add_raw(c, path, sz, 0, 0); 

    return 1; 

} 

 

/* ---------- manifest loading (portable, pure standard C) ---------- */ 

 

int collection_load_manifest(Collection *c, const char *manifest) 

{ 

    FILE *f = fopen(manifest, "r"); 

    char line[1024]; 

    int added = 0; 

    if (!f) return -1; 

    while (fgets(line, sizeof line, f)) { 

        if (!strchr(line, '\n') && !feof(f)) {          /* over-long line: drop remainder */ 

            int ch; 

            while ((ch = fgetc(f)) != '\n' && ch != EOF) { } 

        } 

        trim(line); 

        if (line[0] == '\0' || line[0] == '#') continue; 

        added += collection_add(c, line); 

    } 

    fclose(f); 

    return added; 

} 

 

/* ---------- folder loading (directory listing is OS specific) ---------- */ 

 

typedef struct { char **v; int n, cap; } StrList; 

 

static void sl_push(StrList *l, const char *s) 

{ 

    if (l->n == l->cap) { 

        l->cap = l->cap ? l->cap * 2 : 64; 

        l->v = xrealloc(l->v, (size_t)l->cap * sizeof(char *)); 

    } 

    l->v[l->n++] = xstrdup(s); 

} 

 

static int cmp_str(const void *a, const void *b) 

{ 

    return strcmp(*(char *const *)a, *(char *const *)b); 

} 

 

static int has_ext(const char *name, const char *ext) 

{ 

    size_t nl, el, i; 

    if (!ext || !*ext || strcmp(ext, "*") == 0) return 1; 

    nl = strlen(name); 

    el = strlen(ext); 

    if (nl < el) return 0; 

    for (i = 0; i < el; i++) 

        if (tolower((unsigned char)name[nl - el + i]) != tolower((unsigned char)ext[i])) return 0; 

    return 1; 

} 

 

static int list_dir(const char *dir, const char *ext, StrList *out) 

{ 

#ifdef _WIN32 

    char pattern[1024]; 

    WIN32_FIND_DATAA fd; 

    HANDLE h; 

    if (strlen(dir) + 3 > sizeof pattern) return -1; 

    strcpy(pattern, dir); 

    strcat(pattern, "\\*"); 

    h = FindFirstFileA(pattern, &fd); 

    if (h == INVALID_HANDLE_VALUE) return -1; 

    do { 

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue; 

        if (fd.cFileName[0] == '.') continue; 

        if (has_ext(fd.cFileName, ext)) sl_push(out, fd.cFileName); 

    } while (FindNextFileA(h, &fd)); 

    FindClose(h); 

    return 0; 

#else 

    DIR *d = opendir(dir); 

    struct dirent *e; 

    if (!d) return -1; 

    while ((e = readdir(d)) != NULL) { 

        if (e->d_name[0] == '.') continue;            /* skips ., .. and hidden files */ 

        if (has_ext(e->d_name, ext)) sl_push(out, e->d_name); 

    } 

    closedir(d); 

    return 0; 

#endif 

} 

 

int collection_load_folder(Collection *c, const char *dir, const char *ext) 

{ 

    StrList names = { NULL, 0, 0 }; 

    size_t dl = strlen(dir); 

    int i, added = 0; 

 

    if (list_dir(dir, ext, &names) != 0) return -1; 

    qsort(names.v, (size_t)names.n, sizeof(char *), cmp_str);   /* deterministic doc IDs */ 

    for (i = 0; i < names.n; i++) { 

        size_t len = dl + strlen(names.v[i]) + 2; 

        char *path = xmalloc(len); 

        strcpy(path, dir); 

        if (dl > 0 && dir[dl - 1] != '/' && dir[dl - 1] != '\\') strcat(path, "/"); 

        strcat(path, names.v[i]); 

        added += collection_add(c, path); 

        free(path); 

        free(names.v[i]); 

    } 

    free(names.v); 

    return added; 

} 

 

/* ---------- index construction ---------- */ 

 

typedef struct { Index *ix; int doc; long total, unique; } BuildCtx; 

 

static int build_cb(const char *term, size_t s, size_t e, void *ctx) 

{ 

    BuildCtx *b = ctx; 

    (void)s; (void)e; 

    b->total++; 

    if (index_add_term(b->ix, term, b->doc)) b->unique++; 

    return 0; 

} 

 

Index *collection_build_index(Collection *c, int use_stopwords, double *seconds) 

{ 

    clock_t t0 = clock(); 

    Index *ix = index_create(INDEX_BUCKETS); 

    int i, failed = 0, empty = 0; 

 

    for (i = 0; i < c->count; i++) { 

        Doc *d = &c->docs[i]; 

        size_t len; 

        char *text = read_file(d->path, &len); 

        BuildCtx ctx; 

        if (!text) { 

            fprintf(stderr, "Warning: cannot read '%s' - treated as empty.\n", d->path); 

            d->total_terms = d->unique_terms = 0; 

            failed++; 

            continue; 

        } 

        ctx.ix = ix; ctx.doc = i; ctx.total = 0; ctx.unique = 0; 

        tokenize(text, len, use_stopwords, build_cb, &ctx); 

        d->bytes = (long)len; 

        d->total_terms = ctx.total; 

        d->unique_terms = ctx.unique; 

        if (ctx.total == 0) empty++; 

        free(text); 

    } 

    if (failed || empty) 

        printf("Note: %d unreadable and %d empty/no-term document(s) were indexed with 0 terms.\n", 

               failed, empty); 

    if (seconds) *seconds = (double)(clock() - t0) / (double)CLOCKS_PER_SEC; 

    return ix; 

} 