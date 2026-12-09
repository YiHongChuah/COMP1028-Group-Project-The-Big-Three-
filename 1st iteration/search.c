#include <math.h> 

#include <stdlib.h> 

#include <string.h> 

#include "common.h" 

#include "search.h" 

 

Workspace *ws_create(int ndocs) 

{ 

    Workspace *ws = xmalloc(sizeof *ws); 

    ws->n = ndocs; 

    ws->score = xcalloc((size_t)ndocs, sizeof(double)); 

    ws->mask = xcalloc((size_t)ndocs, sizeof(unsigned long)); 

    ws->touched = xmalloc((size_t)(ndocs ? ndocs : 1) * sizeof(int)); 

    return ws; 

} 

 

void ws_free(Workspace *ws) 

{ 

    if (!ws) return; 

    free(ws->score); 

    free(ws->mask); 

    free(ws->touched); 

    free(ws); 

} 

 

static int query_cb(const char *term, size_t s, size_t e, void *ctx) 

{ 

    Query *q = ctx; 

    int i; 

    (void)s; (void)e; 

    for (i = 0; i < q->n; i++) 

        if (strcmp(q->terms[i], term) == 0) return 0;      /* repeated query term */ 

    if (q->n >= MAX_QTERMS) { q->dropped++; return 0; } 

    strcpy(q->terms[q->n++], term); 

    return 0; 

} 

 

void query_parse(Query *q, const char *text, int use_stopwords) 

{ 

    q->n = 0; 

    q->dropped = 0; 

    tokenize(text, strlen(text), use_stopwords, query_cb, q); 

} 

 

static int popcount_ul(unsigned long m) 

{ 

    int c = 0; 

    while (m) { c += (int)(m & 1UL); m >>= 1; } 

    return c; 

} 

 

static int cmp_result(const void *a, const void *b) 

{ 

    const Result *x = a, *y = b; 

    if (x->score > y->score) return -1; 

    if (x->score < y->score) return 1; 

    return x->doc_id - y->doc_id;                          /* tie-break: lower doc ID first */ 

} 

 

Result *search_index(const Index *ix, Workspace *ws, const Query *q, ScoreMode mode, 

                     int require_all, int *count) 

{ 

    int ntouched = 0, i, k, n = 0; 

    Result *out; 

 

    *count = 0; 

    if (q->n == 0) return NULL; 

 

    for (i = 0; i < q->n; i++) { 

        const Term *t = index_find(ix, q->terms[i]);       /* hash lookup, no document reads */ 

        const Posting *p; 

        double idf; 

        if (!t) continue; 

        idf = log(1.0 + (double)ws->n / (double)t->df); 

        for (p = t->head; p; p = p->next) { 

            int d = p->doc_id; 

            if (ws->mask[d] == 0) ws->touched[ntouched++] = d; 

            ws->mask[d] |= (1UL << i); 

            if (mode == SCORE_TFIDF) ws->score[d] += (1.0 + log((double)p->freq)) * idf; 

            else ws->score[d] += (double)p->freq; 

        } 

    } 

 

    out = ntouched > 0 ? xmalloc((size_t)ntouched * sizeof(Result)) : NULL; 

    for (k = 0; k < ntouched; k++) { 

        int d = ws->touched[k]; 

        int m = popcount_ul(ws->mask[d]); 

        if (!require_all || m == q->n) { 

            out[n].doc_id = d; 

            out[n].score = ws->score[d]; 

            out[n].mask = ws->mask[d]; 

            out[n].matched = m; 

            n++; 

        } 

        ws->score[d] = 0.0;                                /* reset workspace for next query */ 

        ws->mask[d] = 0; 

    } 

    if (n == 0) { free(out); return NULL; } 

    qsort(out, (size_t)n, sizeof(Result), cmp_result); 

    *count = n; 

    return out; 

} 

 

typedef struct { const Query *q; long counts[MAX_QTERMS]; } ScanCtx; 

 

static int scan_cb(const char *term, size_t s, size_t e, void *ctx) 

{ 

    ScanCtx *c = ctx; 

    int i; 

    (void)s; (void)e; 

    for (i = 0; i < c->q->n; i++) 

        if (strcmp(term, c->q->terms[i]) == 0) { c->counts[i]++; break; } 

    return 0; 

} 

 

Result *search_linear(char **texts, const size_t *lens, int ndocs, const Query *q, 

                      int use_stopwords, int require_all, int *count) 

{ 

    Result *out; 

    int d, n = 0; 

 

    *count = 0; 

    if (q->n == 0 || ndocs <= 0) return NULL; 

    out = xmalloc((size_t)ndocs * sizeof(Result)); 

    for (d = 0; d < ndocs; d++) { 

        ScanCtx c; 

        int i, m = 0; 

        double score = 0.0; 

        unsigned long mask = 0; 

        memset(&c, 0, sizeof c); 

        c.q = q; 

        tokenize(texts[d], lens[d], use_stopwords, scan_cb, &c); 

        for (i = 0; i < q->n; i++) 

            if (c.counts[i] > 0) { score += (double)c.counts[i]; mask |= (1UL << i); m++; } 

        if (m == 0 || (require_all && m != q->n)) continue; 

        out[n].doc_id = d; 

        out[n].score = score; 

        out[n].mask = mask; 

        out[n].matched = m; 

        n++; 

    } 

    if (n == 0) { free(out); return NULL; } 

    qsort(out, (size_t)n, sizeof(Result), cmp_result); 

    *count = n; 

    return out; 

} 