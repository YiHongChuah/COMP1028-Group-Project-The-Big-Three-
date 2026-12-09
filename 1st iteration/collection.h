/* collection.h - the set of documents (metadata only) and index construction. */ 

#ifndef COLLECTION_H 

#define COLLECTION_H 

 

#include "index.h" 

 

typedef struct { 

    char *path;              /* full path as loaded */ 

    const char *name;        /* file name (points inside path) */ 

    long bytes; 

    long total_terms;        /* terms after normalisation (filled by index build) */ 

    long unique_terms; 

} Doc; 

 

typedef struct { 

    Doc *docs; 

    int count, cap; 

} Collection; 

 

void collection_init(Collection *c); 

void collection_free(Collection *c); 

void collection_add_raw(Collection *c, const char *path, long bytes, long total, long unique); 

int collection_add(Collection *c, const char *path);           /* 1 = added, 0 = skipped */ 

/* Return number of documents added, or -1 if the folder/manifest cannot be opened. 

   ext is a filename suffix such as ".txt"; "*" or "" accepts every file. */ 

int collection_load_folder(Collection *c, const char *dir, const char *ext); 

int collection_load_manifest(Collection *c, const char *manifest); 

 

/* Reads, tokenises and indexes every document. Fills per-document statistics. */ 

Index *collection_build_index(Collection *c, int use_stopwords, double *seconds); 

 

#endif 