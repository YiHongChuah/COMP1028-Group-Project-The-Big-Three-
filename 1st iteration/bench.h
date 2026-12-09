/* bench.h - benchmarking (linear scan vs inverted index) and retrieval-quality evaluation. */ 

 

#ifndef BENCH_H 

#define BENCH_H 

 

#include "collection.h" 

#include "index.h" 

#include "search.h" 

 

/* Writes benchmark.csv and benchmark_summary.txt in the current directory. */ 

void bench_run(const Index *ix, Workspace *ws, const Collection *col, int use_stopwords, 

               int topk, double build_secs); 

 

/* Precision@K, Recall@K and MRR from a query file and a qrels file. Writes quality.csv. */ 

void quality_run(const Index *ix, Workspace *ws, const Collection *col, int use_stopwords, 

                 int topk, ScoreMode mode, int require_all); 

 

#endif 