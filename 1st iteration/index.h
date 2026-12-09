/* index.h - inverted index: hash table of terms, each with a linked list of postings. */ 

#ifndef INDEX_H 

#define INDEX_H 

 

#include <stddef.h> 

 

typedef struct Posting { 

    int doc_id;              /* 0-based document index */ 

    int freq;                /* occurrences of the term in that document */ 

    struct Posting *next;    /* postings are kept in increasing doc_id order */ 

} Posting; 

 

typedef struct Term { 

    char *word; 

    int df;                  /* document frequency = length of posting list */ 

    long cf;                 /* collection frequency = total occurrences */ 

    Posting *head, *tail; 

    struct Term *next;       /* chaining inside a hash bucket */ 

} Term; 

 

typedef struct { 

    Term **buckets; 

    size_t nbuckets; 

    long num_terms;          /* unique terms */ 

    long num_postings;       /* (term, document) pairs */ 

    long total_tokens;       /* sum of all frequencies */ 

} Index; 

 

Index *index_create(size_t nbuckets); 

void index_free(Index *ix); 

 

/* Registers one occurrence of 'word' in document 'doc_id'. Documents must be fed in 

   increasing doc_id order. Returns 1 if this created a NEW posting (first occurrence 

   of the term in this document), 0 if it only incremented an existing one. */ 

int index_add_term(Index *ix, const char *word, int doc_id); 

/* Appends a complete posting (used when loading a saved index). */ 

void index_add_posting(Index *ix, const char *word, int doc_id, int freq); 

 

const Term *index_find(const Index *ix, const char *word); 

size_t index_memory_estimate(const Index *ix); 

void index_chain_stats(const Index *ix, size_t *used_buckets, size_t *longest_chain); 

 

#endif 