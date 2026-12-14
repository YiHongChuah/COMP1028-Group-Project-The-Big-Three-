# COMP1028 Document Search and Information Retrieval System

A standard C11 document search engine and inverted-index benchmarking tool built without external libraries, AI APIs, or search frameworks.

## Build Instructions

### Windows (MinGW / GCC)
Double-click `build.bat`, or run in Command Prompt / PowerShell inside this folder:
```bat
gcc -std=c11 -Wall -Wextra -O2 -o docsearch.exe main.c common.c tokenizer.c index.c collection.c search.c persist.c bench.c -lm
```

### Linux / macOS / MSYS2
```bash
make
```

## Running the Program
Interactive menu:
```bash
./docsearch        # Windows: docsearch.exe
```
Or pass a document folder directly on the command line (optional extension filter defaults to `.txt`; use `*` for all files):
```bash
./docsearch path/to/corpus .txt
./docsearch path/to/20newsgroups "*"
```

## Features
- **Recursive folder & manifest loading:** Scans nested subfolders and sorts paths deterministically to assign 1-based Document IDs.
- **Deterministic tokenization & normalization:** Splits on non-alphanumeric bytes, converts ASCII letters to lowercase, truncates tokens at 63 characters, and optionally filters an 88-word sorted English stopword list via `bsearch`.
- **Hash-table inverted index:** 131,072-bucket chaining hash table using `djb2`, storing per-term `df`, `cf`, and ascending `doc_id` linked-list postings.
- **Query processing & ranking:** Supports OR and AND semantics, deduplicated query terms (up to 32 terms), reusable `O(postings touched)` accumulator workspace, Basic TF (`sum(tf)`) and TF-IDF (`sum((1 + ln(tf)) * ln(1 + N / df))`), tie-breaking by lower `doc_id`, and keyword-in-context snippets.
- **Persistence:** Saves and reloads the constructed index and collection metadata in a documented plain-text format (`index.dat`).
- **3-way Benchmarking (Option 10):** Compares Experiment A (linear scan), Experiment B (1-bucket linked-list inverted index), and Experiment C (131,072-bucket hash-table inverted index), verifying identical top-K results and exporting `benchmark.csv` and `benchmark_summary.txt`.
- **Retrieval Quality Evaluation (Option 11):** Computes Mean Precision@K, Mean Recall@K, and MRR from query files (one query per line or `qid<TAB>query`) and qrels files (2-column, 3-column, or 4-column TREC format), exporting `quality.csv`.

## Saved Index File Format (`index.dat`)
```text
COMP1028IDX 1
stopwords <0|1>
docs <N>
<bytes> <total_terms> <unique_terms> <path>    (repeated N times; doc_id = 0..N-1)
terms <T> postings <P>
<term> <df> <docid>:<freq> <docid>:<freq> ...  (repeated T times)
```
On reload, `index_load` validates the header, counts, and posting bounds before replacing the active collection and index, so a malformed file never corrupts existing in-memory state.
