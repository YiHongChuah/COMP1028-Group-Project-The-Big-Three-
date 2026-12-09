/* search.h - query parsing, indexed search, linear-scan baseline, ranking. */ 

#ifndef SEARCH_H 

#define SEARCH_H 

 

#include <stddef.h> 

#include "index.h" 

#include "tokenizer.h" 

 

#define MAX_QTERMS 32 

 

typedef struct { 

    char terms[MAX_QTERMS][MAX_TERM_LEN];   /* normalised, de-duplicated */ 

    int n; 

    int dropped;                            /* terms ignored because of MAX_QTERMS */ 

} Query; 

 

typedef struct { 

    int doc_id;                 /* 0-based */ 

    double score; 

    unsigned long mask;         /* bit i set => query term i occurs in the document */ 

    int matched;                /* number of distinct query terms present */ 

} Result; 

 

typedef enum { SCORE_BASIC = 0, SCORE_TFIDF = 1 } ScoreMode; 

 

/* Reusable accumulator so a query costs O(postings touched), not O(documents). */ 

typedef struct { 

    double *score; 

    unsigned long *mask; 

    int *touched; 

    int n; 

} Workspace; 

 

Workspace *ws_create(int ndocs); 

void ws_free(Workspace *ws); 

 

void query_parse(Query *q, const char *text, int use_stopwords); 

 

/* Index search. OR semantics by default; require_all = 1 gives AND semantics. 

   Returns a heap array sorted by score (desc) then doc_id (asc); caller frees. 

   *count = number of matching documents (array may be NULL when 0). */ 

Result *search_index(const Index *ix, Workspace *ws, const Query *q, ScoreMode mode, 

                     int require_all, int *count); 

 

/* Baseline: scans the text of every document (basic term-frequency score only). */ 

Result *search_linear(char **texts, const size_t *lens, int ndocs, const Query *q, 

                      int use_stopwords, int require_all, int *count); 

 

#endif 