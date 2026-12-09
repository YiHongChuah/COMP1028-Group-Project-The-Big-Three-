#include <stdlib.h> 

#include <string.h> 

#include "common.h" 

#include "persist.h" 

#include "tokenizer.h" 

 

/* File format (text): 

     COMP1028IDX 1 

     stopwords <0|1> 

     docs <N> 

     <bytes> <total_terms> <unique_terms> <path>          (N lines, doc ID = line order) 

     terms <T> postings <P> 

     <term> <df> <docid>:<freq> <docid>:<freq> ...        (T lines)                       */ 

 

#define LINE_MAX_LEN 4096 

 

int index_save(const char *path, const Index *ix, const Collection *col, int use_stopwords) 

{ 

    FILE *f = fopen(path, "w"); 

    size_t b; 

    int i, ok; 

 

    if (!f) { fprintf(stderr, "Error: cannot open '%s' for writing.\n", path); return 0; } 

    fprintf(f, "COMP1028IDX 1\nstopwords %d\ndocs %d\n", use_stopwords, col->count); 

    for (i = 0; i < col->count; i++) { 

        const Doc *d = &col->docs[i]; 

        fprintf(f, "%ld %ld %ld %s\n", d->bytes, d->total_terms, d->unique_terms, d->path); 

    } 

    fprintf(f, "terms %ld postings %ld\n", ix->num_terms, ix->num_postings); 

    for (b = 0; b < ix->nbuckets; b++) { 

        const Term *t; 

        for (t = ix->buckets[b]; t; t = t->next) { 

            const Posting *p; 

            fprintf(f, "%s %d", t->word, t->df); 

            for (p = t->head; p; p = p->next) fprintf(f, " %d:%d", p->doc_id, p->freq); 

            fputc('\n', f); 

        } 

    } 

    ok = !ferror(f); 

    if (fclose(f) != 0) ok = 0; 

    if (!ok) fprintf(stderr, "Error: failed while writing '%s'.\n", path); 

    return ok; 

} 

 

static int fail(const char *msg, FILE *f, Index *ix, Collection *tmp) 

{ 

    fprintf(stderr, "Error: index file is invalid (%s).\n", msg); 

    if (f) fclose(f); 

    index_free(ix); 

    collection_free(tmp); 

    return 0; 

} 

 

int index_load(const char *path, Index **out_ix, Collection *col, int *use_stopwords) 

{ 

    FILE *f = fopen(path, "r"); 

    char line[LINE_MAX_LEN], word[MAX_TERM_LEN]; 

    Collection tmp; 

    Index *ix = NULL; 

    int ver, stop, ndocs, i, off; 

    long nterms, npost, t; 

 

    collection_init(&tmp); 

    if (!f) { fprintf(stderr, "Error: cannot open index file '%s'.\n", path); return 0; } 

 

    if (!fgets(line, sizeof line, f) || sscanf(line, "COMP1028IDX %d", &ver) != 1 || ver != 1) 

        return fail("bad header", f, ix, &tmp); 

    if (!fgets(line, sizeof line, f) || sscanf(line, "stopwords %d", &stop) != 1) 

        return fail("bad stopwords line", f, ix, &tmp); 

    if (!fgets(line, sizeof line, f) || sscanf(line, "docs %d", &ndocs) != 1 || ndocs < 0) 

        return fail("bad docs line", f, ix, &tmp); 

 

    for (i = 0; i < ndocs; i++) { 

        long bytes, total, unique; 

        char *p; 

        if (!fgets(line, sizeof line, f)) return fail("truncated document list", f, ix, &tmp); 

        off = 0; 

        if (sscanf(line, "%ld %ld %ld %n", &bytes, &total, &unique, &off) < 3 || off == 0) 

            return fail("bad document line", f, ix, &tmp); 

        p = line + off; 

        p[strcspn(p, "\r\n")] = '\0'; 

        if (*p == '\0' || bytes < 0 || total < 0 || unique < 0) 

            return fail("bad document line", f, ix, &tmp); 

        collection_add_raw(&tmp, p, bytes, total, unique); 

    } 

 

    if (!fgets(line, sizeof line, f) || sscanf(line, "terms %ld postings %ld", &nterms, &npost) != 2 

        || nterms < 0 || npost < 0) 

        return fail("bad terms line", f, ix, &tmp); 

 

    ix = index_create(131072u); 

    for (t = 0; t < nterms; t++) { 

        int df, j; 

        if (fscanf(f, "%63s %d", word, &df) != 2 || df <= 0)      /* 63 = MAX_TERM_LEN - 1 */ 

            return fail("bad term entry", f, ix, &tmp); 

        for (j = 0; j < df; j++) { 

            int d, fr; 

            if (fscanf(f, " %d:%d", &d, &fr) != 2 || d < 0 || d >= ndocs || fr <= 0) 

                return fail("bad posting", f, ix, &tmp); 

            index_add_posting(ix, word, d, fr); 

        } 

    } 

    if (ix->num_terms != nterms || ix->num_postings != npost) 

        return fail("counts do not match header", f, ix, &tmp); 

 

    fclose(f); 

    collection_free(col); 

    *col = tmp; 

    *out_ix = ix; 

    *use_stopwords = stop ? 1 : 0; 

    return 1; 

} 