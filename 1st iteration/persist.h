/* persist.h - save / reload the index (plain-text format, see README). */ 

#ifndef PERSIST_H 

#define PERSIST_H 

 

#include "collection.h" 

#include "index.h" 

 

/* Returns 1 on success, 0 on failure (message printed to stderr). */ 

int index_save(const char *path, const Index *ix, const Collection *col, int use_stopwords); 

/* On success replaces *col with the stored collection metadata and returns a new index. */ 

int index_load(const char *path, Index **out_ix, Collection *col, int *use_stopwords); 

 

#endif 