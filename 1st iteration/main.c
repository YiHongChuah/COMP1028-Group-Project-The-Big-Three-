/* main.c - menu-driven Document Search and Information Retrieval System (COMP1028). */ 

#include <ctype.h> 

#include <limits.h> 

#include <stdlib.h> 

#include <string.h> 

#include <time.h> 

#include "common.h" 

#include "tokenizer.h" 

#include "index.h" 

#include "collection.h" 

#include "search.h" 

#include "persist.h" 

#include "bench.h" 

 

#define TOPN 10 

 

typedef struct { 

    Collection col; 

    Index *ix; 

    Workspace *ws; 

    int topk; 

    ScoreMode score; 

    int require_all;          /* 0 = OR, 1 = AND */ 

    int use_stop; 

    double build_secs; 

    /* last search (for the report) */ 

    Result *last; 

    int last_count; 

    Query last_q; 

    char last_text[512]; 

    ScoreMode last_score; 

    int last_all; 

} App; 

 

/* ---------- state management ---------- */ 

 

static void clear_last(App *a) 

{ 

    free(a->last); 

    a->last = NULL; 

    a->last_count = 0; 

    a->last_text[0] = '\0'; 

} 

 

static void clear_index(App *a) 

{ 

    index_free(a->ix); 

    ws_free(a->ws); 

    a->ix = NULL; 

    a->ws = NULL; 

    clear_last(a); 

} 

 

static void app_init(App *a) 

{ 

    memset(a, 0, sizeof *a); 

    collection_init(&a->col); 

    a->topk = 10; 

    a->score = SCORE_TFIDF; 

    a->use_stop = 1; 

} 

 

static void app_free(App *a) 

{ 

    clear_index(a); 

    collection_free(&a->col); 

} 

 

/* ---------- statistics ---------- */ 

 

static int term_better(const Term *a, const Term *b) 

{ 

    return a->cf > b->cf || (a->cf == b->cf && strcmp(a->word, b->word) < 0); 

} 

 

static void write_stats(FILE *out, const App *a) 

{ 

    const Collection *c = &a->col; 

    long total = 0, mn = LONG_MAX, mx = 0, bytes = 0; 

    int i, empty = 0, shown; 

 

    for (i = 0; i < c->count; i++) { 

        long t = c->docs[i].total_terms; 

        total += t; 

        bytes += c->docs[i].bytes; 

        if (t < mn) mn = t; 

        if (t > mx) mx = t; 

        if (t == 0) empty++; 

    } 

    if (c->count == 0) mn = 0; 

    fprintf(out, "--- Collection statistics ---\n"); 

    fprintf(out, "Documents                    : %d\n", c->count); 

    fprintf(out, "Total size                   : %.2f MB\n", (double)bytes / 1048576.0); 

    if (!a->ix) { 

        fprintf(out, "Index                        : not built yet (term counts unavailable)\n"); 

        return; 

    } 

    fprintf(out, "Total terms (normalised)     : %ld\n", total); 

    fprintf(out, "Unique terms (vocabulary)    : %ld\n", a->ix->num_terms); 

    fprintf(out, "Terms per document           : min %ld, max %ld, average %.1f\n", mn, mx, 

            c->count ? (double)total / c->count : 0.0); 

    fprintf(out, "Empty / no-term documents    : %d\n", empty); 

    fprintf(out, "Stopword removal             : %s\n", a->use_stop ? "on" : "off"); 

 

    { 

        size_t used, longest; 

        const Term *top[TOPN], *longest_list = NULL; 

        int nt = 0, k; 

        size_t b; 

 

        index_chain_stats(a->ix, &used, &longest); 

        for (b = 0; b < a->ix->nbuckets; b++) { 

            const Term *t; 

            for (t = a->ix->buckets[b]; t; t = t->next) { 

                int pos; 

                if (!longest_list || t->df > longest_list->df || 

                    (t->df == longest_list->df && strcmp(t->word, longest_list->word) < 0)) 

                    longest_list = t; 

                if (nt < TOPN) pos = nt++; 

                else if (term_better(t, top[TOPN - 1])) pos = TOPN - 1; 

                else continue; 

                top[pos] = t; 

                while (pos > 0 && term_better(top[pos], top[pos - 1])) { 

                    const Term *tmp = top[pos]; 

                    top[pos] = top[pos - 1]; 

                    top[pos - 1] = tmp; 

                    pos--; 

                } 

            } 

        } 

        fprintf(out, "--- Index statistics ---\n"); 

        fprintf(out, "Posting entries              : %ld (avg %.2f per term)\n", a->ix->num_postings, 

                a->ix->num_terms ? (double)a->ix->num_postings / (double)a->ix->num_terms : 0.0); 

        fprintf(out, "Hash table                   : %lu buckets, %lu used, longest chain %lu\n", 

                (unsigned long)a->ix->nbuckets, (unsigned long)used, (unsigned long)longest); 

        fprintf(out, "Index memory (estimate)      : %.2f MB\n", (double)index_memory_estimate(a->ix) / 1048576.0); 

        if (a->build_secs > 0) fprintf(out, "Last build time              : %.3f s\n", a->build_secs); 

        if (longest_list) 

            fprintf(out, "Longest posting list         : '%s' in %d documents\n", longest_list->word, longest_list->df); 

        fprintf(out, "Most frequent terms          :"); 

        for (k = 0; k < nt; k++) fprintf(out, " %s(%ld)", top[k]->word, top[k]->cf); 

        fputc('\n', out); 

    } 

 

    fprintf(out, "--- Per-document statistics ---\n"); 

    fprintf(out, "%-6s %-32s %10s %10s %10s\n", "ID", "File", "Bytes", "Terms", "Unique"); 

    shown = c->count < 15 ? c->count : 15; 

    for (i = 0; i < shown; i++) { 

        const Doc *d = &c->docs[i]; 

        fprintf(out, "%-6d %-32.32s %10ld %10ld %10ld\n", i + 1, d->name, d->bytes, d->total_terms, d->unique_terms); 

    } 

    if (c->count > shown) 

        fprintf(out, "... %d more (all documents are written to doc_stats.csv by 'Save report')\n", c->count - shown); 

} 

 

/* ---------- search ---------- */ 

 

static void print_matched(FILE *out, const Query *q, unsigned long mask) 

{ 

    int i, first = 1; 

    for (i = 0; i < q->n; i++) 

        if (mask & (1UL << i)) { 

            fprintf(out, "%s%s", first ? "" : ", ", q->terms[i]); 

            first = 0; 

        } 

} 

 

typedef struct { const Query *q; size_t s, e; int found; } SnipCtx; 

 

static int snip_cb(const char *term, size_t s, size_t e, void *ctx) 

{ 

    SnipCtx *c = ctx; 

    int i; 

    for (i = 0; i < c->q->n; i++) 

        if (strcmp(term, c->q->terms[i]) == 0) { c->s = s; c->e = e; c->found = 1; return 1; } 

    return 0; 

} 

 

/* Prints a short context window around the first query-term occurrence in one document. */ 

static void print_snippet(const char *path, const Query *q, int use_stop) 

{ 

    size_t len, from, to, i; 

    char *text = read_file(path, &len); 

    SnipCtx c; 

    if (!text) { puts("      (document could not be read for a snippet)"); return; } 

    c.q = q; c.s = c.e = 0; c.found = 0; 

    tokenize(text, len, use_stop, snip_cb, &c); 

    if (c.found) { 

        from = c.s > 50 ? c.s - 50 : 0; 

        to = c.e + 50 < len ? c.e + 50 : len; 

        printf("      %s", from > 0 ? "..." : ""); 

        for (i = from; i < to; i++) { 

            unsigned char ch = (unsigned char)text[i]; 

            putchar((ch < 32 || ch > 126) ? ' ' : (int)ch); 

        } 

        printf("%s\n", to < len ? "..." : ""); 

    } 

    free(text); 

} 

 

static void print_results(const App *a, int show_snippets) 

{ 

    int k, shown = a->last_count < a->topk ? a->last_count : a->topk; 

    printf("\nTop %d of %d matching document(s):\n", shown, a->last_count); 

    printf("%-5s %-6s %-30s %10s  %s\n", "Rank", "ID", "File", "Score", "Matched terms"); 

    for (k = 0; k < shown; k++) { 

        const Result *r = &a->last[k]; 

        printf("%-5d %-6d %-30.30s %10.4f  ", k + 1, r->doc_id + 1, a->col.docs[r->doc_id].name, r->score); 

        print_matched(stdout, &a->last_q, r->mask); 

        putchar('\n'); 

        if (show_snippets) print_snippet(a->col.docs[r->doc_id].path, &a->last_q, a->use_stop); 

    } 

} 

 

static void do_search(App *a) 

{ 

    char line[512]; 

    Query q; 

    Result *res; 

    int count, i, any_missing = 0; 

    clock_t t0, t1; 

 

    if (!a->ix) { puts("No index available. Use 'Load collection' + 'Build index' (or 'Load saved index') first."); return; } 

    if (!read_line("Enter query: ", line, sizeof line)) return; 

    query_parse(&q, line, a->use_stop); 

    if (q.n == 0) { 

        puts("The query has no searchable terms (it is empty, only punctuation, or only stopwords)."); 

        return; 

    } 

    t0 = clock(); 

    res = search_index(a->ix, a->ws, &q, a->score, a->require_all, &count); 

    t1 = clock(); 

 

    printf("Normalised query terms: "); 

    for (i = 0; i < q.n; i++) printf("%s%s", i ? ", " : "", q.terms[i]); 

    printf("   [%s, %s]\n", a->score == SCORE_TFIDF ? "TF-IDF" : "basic TF", a->require_all ? "AND" : "OR"); 

    if (q.dropped) printf("Warning: only the first %d distinct terms are used (%d ignored).\n", MAX_QTERMS, q.dropped); 

 

    clear_last(a); 

    a->last = res; 

    a->last_count = count; 

    a->last_q = q; 

    a->last_score = a->score; 

    a->last_all = a->require_all; 

    strncpy(a->last_text, line, sizeof a->last_text - 1); 

    a->last_text[sizeof a->last_text - 1] = '\0'; 

 

    if (count == 0) { 

        puts("No documents match your query."); 

        for (i = 0; i < q.n; i++) 

            if (!index_find(a->ix, q.terms[i])) { 

                printf("%s'%s'", any_missing ? ", " : "Terms not found in the index: ", q.terms[i]); 

                any_missing = 1; 

            } 

        if (any_missing) putchar('\n'); 

        return; 

    } 

    print_results(a, 1); 

    printf("\nSearch time: %.3f ms\n", (double)(t1 - t0) * 1000.0 / (double)CLOCKS_PER_SEC); 

} 

 

/* ---------- other menu actions ---------- */ 

 

static void do_load(App *a) 

{ 

    char path[512], ext[64]; 

    Collection tmp; 

    int mode, n, r; 

 

    puts("  1) Load every document in a folder"); 

    puts("  2) Load the documents listed in a manifest file (one path per line)"); 

    r = read_int("Choice [1-2]: ", 1, 2, INT_MIN, &mode); 

    if (r <= 0) { if (r == 0) puts("Invalid choice."); return; } 

    if (!read_line(mode == 1 ? "Folder path: " : "Manifest file path: ", path, sizeof path)) return; 

    if (path[0] == '\0') { puts("The path must not be empty."); return; } 

 

    collection_init(&tmp); 

    if (mode == 1) { 

        if (!read_line("File extension filter [.txt] (* = all files): ", ext, sizeof ext)) return; 

        if (ext[0] == '\0') strcpy(ext, ".txt"); 

        n = collection_load_folder(&tmp, path, ext); 

        if (n < 0) { printf("Error: cannot open folder '%s'.\n", path); return; } 

    } else { 

        n = collection_load_manifest(&tmp, path); 

        if (n < 0) { printf("Error: cannot open manifest '%s'.\n", path); return; } 

    } 

    if (n == 0) { puts("No readable documents were found; the previous collection (if any) is kept."); collection_free(&tmp); return; } 

 

    clear_index(a); 

    collection_free(&a->col); 

    a->col = tmp; 

    printf("Loaded %d document(s). Now choose 'Build index'.\n", a->col.count); 

} 

 

static void do_build(App *a) 

{ 

    if (a->col.count == 0) { puts("No collection loaded. Use 'Load collection' first."); return; } 

    clear_index(a); 

    puts("Building index..."); 

    a->ix = collection_build_index(&a->col, a->use_stop, &a->build_secs); 

    a->ws = ws_create(a->col.count); 

    printf("Index built in %.3f s.\n", a->build_secs); 

    write_stats(stdout, a); 

} 

 

static void do_view(App *a) 

{ 

    int id, r; 

    char prompt[64], *text; 

    size_t len, i, limit = 2000; 

    const Doc *d; 

 

    if (a->col.count == 0) { puts("No collection loaded."); return; } 

    sprintf(prompt, "Document ID [1-%d]: ", a->col.count); 

    r = read_int(prompt, 1, a->col.count, INT_MIN, &id); 

    if (r <= 0) { if (r == 0) puts("Invalid document ID."); return; } 

    d = &a->col.docs[id - 1]; 

    printf("\nDocument %d: %s\nPath   : %s\nSize   : %ld bytes\nTerms  : %ld total, %ld unique\n", 

           id, d->name, d->path, d->bytes, d->total_terms, d->unique_terms); 

    text = read_file(d->path, &len); 

    if (!text) { puts("Error: this document can no longer be read."); return; } 

    if (len == 0) { puts("(the document is empty)"); free(text); return; } 

    puts("--------------------------------------------------"); 

    for (i = 0; i < len && i < limit; i++) { 

        unsigned char ch = (unsigned char)text[i]; 

        putchar((ch == '\n' || ch == '\t' || (ch >= 32 && ch < 127)) ? (int)ch : ' '); 

    } 

    if (len > limit) printf("\n... (%lu more bytes not shown)", (unsigned long)(len - limit)); 

    puts("\n--------------------------------------------------"); 

    free(text); 

} 

 

static void do_settings(App *a) 

{ 

    for (;;) { 

        int c, r, v; 

        printf("\nSettings: top-K = %d | scoring = %s | match = %s | stopwords = %s\n", a->topk, 

               a->score == SCORE_TFIDF ? "TF-IDF" : "basic TF", a->require_all ? "AND" : "OR", 

               a->use_stop ? "on" : "off"); 

        puts("  1) Number of results to display\n  2) Scoring formula\n  3) Match mode (OR / AND)\n" 

             "  4) Stopword removal (requires re-building the index)\n  0) Back"); 

        r = read_int("Choice: ", 0, 4, INT_MIN, &c); 

        if (r < 0 || (r == 1 && c == 0)) return; 

        if (r == 0) { puts("Invalid choice."); continue; } 

        switch (c) { 

        case 1: 

            r = read_int("Top K [1-100]: ", 1, 100, a->topk, &v); 

            if (r == 1) a->topk = v; else if (r == 0) puts("Invalid value (1-100 expected)."); 

            break; 

        case 2: 

            r = read_int("1 = basic term frequency, 2 = TF-IDF: ", 1, 2, INT_MIN, &v); 

            if (r == 1) a->score = v == 2 ? SCORE_TFIDF : SCORE_BASIC; else if (r == 0) puts("Invalid choice."); 

            break; 

        case 3: 

            r = read_int("1 = OR (any term), 2 = AND (all terms): ", 1, 2, INT_MIN, &v); 

            if (r == 1) a->require_all = (v == 2); else if (r == 0) puts("Invalid choice."); 

            break; 

        case 4: 

            r = read_int("1 = on, 2 = off: ", 1, 2, INT_MIN, &v); 

            if (r == 1 && (v == 1) != a->use_stop) { 

                a->use_stop = (v == 1); 

                if (a->ix) { clear_index(a); puts("Setting changed: the index was discarded, please build it again."); } 

            } else if (r == 0) puts("Invalid choice."); 

            break; 

        default: break; 

        } 

    } 

} 

 

static void do_report(App *a) 

{ 

    FILE *f; 

    int i; 

    time_t now = time(NULL); 

    char stamp[64]; 

 

    if (!a->ix) { puts("Nothing to report yet: build or load an index first."); return; } 

    f = fopen("report.txt", "w"); 

    if (!f) { puts("Error: cannot create report.txt."); return; } 

    if (strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", localtime(&now)) == 0) strcpy(stamp, "unknown"); 

    fprintf(f, "Document Search and Information Retrieval System - report (%s)\n\n", stamp); 

    fprintf(f, "Settings: top-K %d, scoring %s, match %s\n\n", a->topk, 

            a->score == SCORE_TFIDF ? "TF-IDF" : "basic TF", a->require_all ? "AND" : "OR"); 

    write_stats(f, a); 

    if (a->last_text[0]) { 

        int shown = a->last_count < a->topk ? a->last_count : a->topk, k; 

        fprintf(f, "\n--- Last search ---\nQuery: %s\nScoring: %s, match %s\n", a->last_text, 

                a->last_score == SCORE_TFIDF ? "TF-IDF" : "basic TF", a->last_all ? "AND" : "OR"); 

        if (a->last_count == 0) fprintf(f, "No documents matched.\n"); 

        else { 

            fprintf(f, "%d matching document(s); top %d:\n", a->last_count, shown); 

            for (k = 0; k < shown; k++) { 

                fprintf(f, "%d. [ID %d] %s  score=%.4f  terms: ", k + 1, a->last[k].doc_id + 1, 

                        a->col.docs[a->last[k].doc_id].name, a->last[k].score); 

                print_matched(f, &a->last_q, a->last[k].mask); 

                fputc('\n', f); 

            } 

        } 

    } 

    fclose(f); 

 

    f = fopen("doc_stats.csv", "w"); 

    if (f) { 

        fprintf(f, "id,file,bytes,total_terms,unique_terms\n"); 

        for (i = 0; i < a->col.count; i++) { 

            const Doc *d = &a->col.docs[i]; 

            fprintf(f, "%d,", i + 1); 

            fprint_csv_field(f, d->name); 

            fprintf(f, ",%ld,%ld,%ld\n", d->bytes, d->total_terms, d->unique_terms); 

        } 

        fclose(f); 

    } 

    if (a->last_text[0] && a->last_count > 0) { 

        f = fopen("results.csv", "w"); 

        if (f) { 

            int k, shown = a->last_count < a->topk ? a->last_count : a->topk; 

            fprintf(f, "rank,doc_id,file,score,matched_terms\n"); 

            for (k = 0; k < shown; k++) { 

                int q; 

                int first = 1; 

                fprintf(f, "%d,%d,", k + 1, a->last[k].doc_id + 1); 

                fprint_csv_field(f, a->col.docs[a->last[k].doc_id].name); 

                fprintf(f, ",%.4f,\"", a->last[k].score); 

                for (q = 0; q < a->last_q.n; q++) 

                    if (a->last[k].mask & (1UL << q)) { 

                        fprintf(f, "%s%s", first ? "" : ";", a->last_q.terms[q]); 

                        first = 0; 

                    } 

                fputs("\"\n", f); 

            } 

            fclose(f); 

        } 

    } 

    puts("Saved report.txt, doc_stats.csv and (if a search was run) results.csv."); 

} 

 

static void do_save_index(App *a) 

{ 

    char path[512]; 

    if (!a->ix) { puts("No index to save. Build one first."); return; } 

    if (!read_line("Index file name [index.dat]: ", path, sizeof path)) return; 

    if (path[0] == '\0') strcpy(path, "index.dat"); 

    if (index_save(path, a->ix, &a->col, a->use_stop)) printf("Index saved to '%s'.\n", path); 

} 

 

static void do_load_index(App *a) 

{ 

    char path[512]; 

    Index *ix = NULL; 

    int stop = 1; 

    clock_t t0; 

 

    if (!read_line("Index file name [index.dat]: ", path, sizeof path)) return; 

    if (path[0] == '\0') strcpy(path, "index.dat"); 

    t0 = clock(); 

    /* index_load only replaces the collection on success, so a bad file leaves the 

       current collection and index untouched. */ 

    if (!index_load(path, &ix, &a->col, &stop)) { puts("Nothing was loaded; the current state is unchanged."); return; } 

    clear_index(a);                       /* drop the old index and last results */ 

    a->ix = ix; 

    a->use_stop = stop; 

    a->ws = ws_create(a->col.count); 

    a->build_secs = 0; 

    printf("Index loaded in %.3f s: %d documents, %ld terms, %ld postings.\n", 

           (double)(clock() - t0) / (double)CLOCKS_PER_SEC, a->col.count, ix->num_terms, ix->num_postings); 

} 

 

static void print_menu(void) 

{ 

    puts("\n=========== Document Search & Information Retrieval ==========="); 

    puts(" 1) Load collection          7) Save results / report"); 

    puts(" 2) Build index              8) Save index to file"); 

    puts(" 3) Show statistics          9) Load index from file"); 

    puts(" 4) Search                  10) Benchmark (linear scan vs index)"); 

    puts(" 5) View document           11) Retrieval quality (P@K, R@K, MRR)"); 

    puts(" 6) Settings                 0) Exit"); 

} 

 

int main(int argc, char **argv) 

{ 

    App app; 

    int running = 1; 

 

    app_init(&app); 

    puts("COMP1028 Document Search and Information Retrieval System"); 

    if (argc >= 2) {                                   /* optional: docsearch <folder> [ext] */ 

        const char *ext = argc >= 3 ? argv[2] : ".txt"; 

        int n = collection_load_folder(&app.col, argv[1], ext); 

        if (n < 0) printf("Error: cannot open folder '%s'.\n", argv[1]); 

        else if (n == 0) printf("No '%s' documents found in '%s'.\n", ext, argv[1]); 

        else { 

            printf("Loaded %d document(s) from '%s'.\n", n, argv[1]); 

            do_build(&app); 

        } 

    } 

    while (running) { 

        int choice, r; 

        print_menu(); 

        r = read_int("Select an option [0-11]: ", 0, 11, INT_MIN, &choice); 

        if (r < 0) break;                              /* EOF */ 

        if (r == 0) { puts("Invalid choice. Please enter a number from 0 to 11."); continue; } 

        switch (choice) { 

        case 1: do_load(&app); break; 

        case 2: do_build(&app); break; 

        case 3: 

            if (app.col.count == 0) puts("No collection loaded."); 

            else write_stats(stdout, &app); 

            break; 

        case 4: do_search(&app); break; 

        case 5: do_view(&app); break; 

        case 6: do_settings(&app); break; 

        case 7: do_report(&app); break; 

        case 8: do_save_index(&app); break; 

        case 9: do_load_index(&app); break; 

        case 10: 

            if (!app.ix) puts("Build or load an index first."); 

            else bench_run(app.ix, app.ws, &app.col, app.use_stop, app.topk, app.build_secs); 

            break; 

        case 11: 

            if (!app.ix) puts("Build or load an index first."); 

            else quality_run(app.ix, app.ws, &app.col, app.use_stop, app.topk, app.score, app.require_all); 

            break; 

        case 0: running = 0; break; 

        default: break; 

        } 

    } 

    app_free(&app); 

    puts("Goodbye."); 

    return 0; 

} 