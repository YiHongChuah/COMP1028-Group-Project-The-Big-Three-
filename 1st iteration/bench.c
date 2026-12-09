#include <stdlib.h> 

#include <string.h> 

#include <time.h> 

#include "common.h" 

#include "bench.h" 

 

/* ---------- helpers ---------- */ 

 

static char **load_lines(const char *path, int *n) 

{ 

    FILE *f = fopen(path, "r"); 

    char buf[1024], **v = NULL; 

    int cnt = 0, cap = 0; 

    *n = 0; 

    if (!f) return NULL; 

    while (fgets(buf, sizeof buf, f)) { 

        if (!strchr(buf, '\n') && !feof(f)) { 

            int c; 

            while ((c = fgetc(f)) != '\n' && c != EOF) { } 

        } 

        trim(buf); 

        if (buf[0] == '\0') continue; 

        if (cnt == cap) { cap = cap ? cap * 2 : 32; v = xrealloc(v, (size_t)cap * sizeof(char *)); } 

        v[cnt++] = xstrdup(buf); 

    } 

    fclose(f); 

    *n = cnt; 

    return v; 

} 

 

static void free_lines(char **v, int n) 

{ 

    int i; 

    for (i = 0; i < n; i++) free(v[i]); 

    free(v); 

} 

 

typedef void (*run_fn)(void *); 

 

/* Average wall/CPU time per call in microseconds: repeat until >= 20 ms have elapsed so 

   that the coarse clock() resolution does not dominate the measurement. */ 

static double time_us(run_fn fn, void *ctx) 

{ 

    clock_t t0 = clock(), t1, min_ticks = CLOCKS_PER_SEC / 50; 

    long reps = 0; 

    if (min_ticks < 1) min_ticks = 1; 

    do { 

        fn(ctx); 

        reps++; 

        t1 = clock(); 

    } while ((t1 - t0) < min_ticks && reps < 100000L); 

    return (double)(t1 - t0) * 1e6 / (double)CLOCKS_PER_SEC / (double)reps; 

} 

 

typedef struct { const Index *ix; Workspace *ws; const Query *q; int all; } IdxRun; 

typedef struct { char **texts; const size_t *lens; int nd; const Query *q; int stop; int all; } LinRun; 

 

static void run_idx(void *c) 

{ 

    IdxRun *r = c; 

    int n; 

    Result *res = search_index(r->ix, r->ws, r->q, SCORE_BASIC, r->all, &n); 

    free(res); 

} 

 

static void run_lin(void *c) 

{ 

    LinRun *r = c; 

    int n; 

    Result *res = search_linear(r->texts, r->lens, r->nd, r->q, r->stop, r->all, &n); 

    free(res); 

} 

 

static int same_topk(const Result *a, int na, const Result *b, int nb, int k) 

{ 

    int i; 

    if (na != nb) return 0; 

    if (k > na) k = na; 

    for (i = 0; i < k; i++) 

        if (a[i].doc_id != b[i].doc_id || a[i].score != b[i].score) return 0; 

    return 1; 

} 

 

/* ---------- benchmark ---------- */ 

 

static void print_summary(FILE *o, const Index *ix, const Collection *col, int nq, int agree, 

                          double sum_i, double sum_l, double max_i, double max_l, 

                          double build_secs) 

{ 

    double avg_i = nq ? sum_i / nq : 0.0, avg_l = nq ? sum_l / nq : 0.0; 

    fprintf(o, "\n=== Benchmark summary (basic term-frequency scoring, OR semantics) ===\n"); 

    fprintf(o, "Documents                : %d\n", col->count); 

    fprintf(o, "Unique indexed terms     : %ld\n", ix->num_terms); 

    fprintf(o, "Posting entries          : %ld\n", ix->num_postings); 

    fprintf(o, "Index memory (estimate)  : %.2f MB\n", (double)index_memory_estimate(ix) / 1048576.0); 

    if (build_secs > 0) fprintf(o, "Index construction time  : %.3f s (last build)\n", build_secs); 

    else fprintf(o, "Index construction time  : n/a (index was loaded from file or build was too fast to time)\n"); 

    fprintf(o, "Queries benchmarked      : %d\n", nq); 

    fprintf(o, "Indexed  avg latency     : %.2f us   worst: %.2f us   throughput: %.0f q/s\n", 

            avg_i, max_i, avg_i > 0 ? 1e6 / avg_i : 0.0); 

    fprintf(o, "Linear   avg latency     : %.2f us   worst: %.2f us   throughput: %.0f q/s\n", 

            avg_l, max_l, avg_l > 0 ? 1e6 / avg_l : 0.0); 

    fprintf(o, "Average speed-up         : %.1fx\n", avg_i > 0 ? avg_l / avg_i : 0.0); 

    fprintf(o, "Result lists identical   : %d / %d queries\n", agree, nq); 

} 

 

void bench_run(const Index *ix, Workspace *ws, const Collection *col, int use_stopwords, 

               int topk, double build_secs) 

{ 

    static const char *defaults[] = { 

        "computer", "system", "data", "people", "government", "space shuttle", 

        "boundary layer", "high speed flow", "free-software license", "quantumbanana" 

    }; 

    char path[512], **qs; 

    int nq, i, unread = 0, ran = 0, agree = 0, N = col->count; 

    char **texts; 

    size_t *lens; 

    double sum_i = 0, sum_l = 0, max_i = 0, max_l = 0; 

    FILE *csv, *sum; 

 

    if (!read_line("Query file (one query per line; blank = built-in set): ", path, sizeof path)) return; 

    if (path[0]) { 

        qs = load_lines(path, &nq); 

        if (!qs) { puts("Error: cannot read the query file, or it contains no queries."); return; } 

    } else { 

        nq = (int)(sizeof defaults / sizeof defaults[0]); 

        qs = xmalloc((size_t)nq * sizeof(char *)); 

        for (i = 0; i < nq; i++) qs[i] = xstrdup(defaults[i]); 

    } 

    csv = fopen("benchmark.csv", "w"); 

    if (!csv) { puts("Error: cannot create benchmark.csv."); free_lines(qs, nq); return; } 

 

    texts = xcalloc((size_t)N, sizeof(char *)); 

    lens = xcalloc((size_t)N, sizeof(size_t)); 

    puts("Loading document text into memory for the linear-scan baseline..."); 

    for (i = 0; i < N; i++) { 

        texts[i] = read_file(col->docs[i].path, &lens[i]); 

        if (!texts[i]) { texts[i] = xstrdup(""); lens[i] = 0; unread++; } 

    } 

    if (unread) printf("Warning: %d document(s) could not be read (treated as empty).\n", unread); 

 

    fprintf(csv, "query,terms,matches,index_us,linear_us,speedup,same_results\n"); 

    printf("\n%-4s %-24s %8s %12s %12s %9s %5s\n", "#", "Query", "Matches", "Index(us)", "Linear(us)", "Speedup", "Same"); 

    for (i = 0; i < nq; i++) { 

        Query q; 

        IdxRun ir; 

        LinRun lr; 

        int ci, cl, same; 

        Result *ri, *rl; 

        double ui, ul; 

 

        query_parse(&q, qs[i], use_stopwords); 

        if (q.n == 0) { printf("%-4d %-24.24s (no searchable terms - skipped)\n", i + 1, qs[i]); continue; } 

        ir.ix = ix; ir.ws = ws; ir.q = &q; ir.all = 0; 

        lr.texts = texts; lr.lens = lens; lr.nd = N; lr.q = &q; lr.stop = use_stopwords; lr.all = 0; 

 

        ri = search_index(ix, ws, &q, SCORE_BASIC, 0, &ci);       /* correctness check */ 

        rl = search_linear(texts, lens, N, &q, use_stopwords, 0, &cl); 

        same = same_topk(ri, ci, rl, cl, topk); 

        free(ri); 

        free(rl); 

 

        ui = time_us(run_idx, &ir); 

        ul = time_us(run_lin, &lr); 

        sum_i += ui; sum_l += ul; 

        if (ui > max_i) max_i = ui; 

        if (ul > max_l) max_l = ul; 

        agree += same; 

        ran++; 

        printf("%-4d %-24.24s %8d %12.2f %12.2f %8.1fx %5s\n", i + 1, qs[i], ci, ui, ul, 

               ui > 0 ? ul / ui : 0.0, same ? "yes" : "NO"); 

        fprint_csv_field(csv, qs[i]); 

        fprintf(csv, ",%d,%d,%.3f,%.3f,%.2f,%d\n", q.n, ci, ui, ul, ui > 0 ? ul / ui : 0.0, same); 

    } 

    fclose(csv); 

 

    print_summary(stdout, ix, col, ran, agree, sum_i, sum_l, max_i, max_l, build_secs); 

    sum = fopen("benchmark_summary.txt", "w"); 

    if (sum) { 

        print_summary(sum, ix, col, ran, agree, sum_i, sum_l, max_i, max_l, build_secs); 

        fclose(sum); 

        puts("Saved benchmark.csv and benchmark_summary.txt"); 

    } 

    for (i = 0; i < N; i++) free(texts[i]); 

    free(texts); 

    free(lens); 

    free_lines(qs, nq); 

} 

 

/* ---------- retrieval quality (Precision@K, Recall@K, MRR) ---------- */ 

 

typedef struct { int qid; int doc; } Qrel; 

 

static int name_matches(const char *docname, const char *key) 

{ 

    size_t kl = strlen(key), dl = strlen(docname); 

    if (strcmp(docname, key) == 0) return 1; 

    /* allow the key to omit the extension: "12" matches "12.txt" */ 

    return dl > kl && strncmp(docname, key, kl) == 0 && docname[kl] == '.' 

           && strchr(docname + kl + 1, '.') == NULL; 

} 

 

void quality_run(const Index *ix, Workspace *ws, const Collection *col, int use_stopwords, 

                 int topk, ScoreMode mode, int require_all) 

{ 

    char qpath[512], rpath[512], buf[1024], name[256]; 

    char **qs; 

    int nq, i, j, nqrel = 0, capq = 0, unmapped = 0, evaluated = 0, skipped = 0; 

    Qrel *qrels = NULL; 

    FILE *f, *csv; 

    double sp = 0, sr = 0, smrr = 0; 

 

    if (!read_line("Query file (one query per line; query number = line order): ", qpath, sizeof qpath)) return; 

    if (!read_line("Qrels file (lines: query_number document_name [relevance]): ", rpath, sizeof rpath)) return; 

    qs = load_lines(qpath, &nq); 

    if (!qs) { puts("Error: cannot read the query file, or it contains no queries."); return; } 

    f = fopen(rpath, "r"); 

    if (!f) { puts("Error: cannot open the qrels file."); free_lines(qs, nq); return; } 

 

    while (fgets(buf, sizeof buf, f)) { 

        int qid, rel = 1, got, d, found = -1; 

        if (!strchr(buf, '\n') && !feof(f)) { 

            int c; 

            while ((c = fgetc(f)) != '\n' && c != EOF) { } 

        } 

        got = sscanf(buf, "%d %255s %d", &qid, name, &rel); 

        if (got < 2) continue;                       /* blank / malformed line */ 

        if (got == 3 && rel < 1) continue;           /* judged not relevant */ 

        for (d = 0; d < col->count && found < 0; d++) 

            if (name_matches(col->docs[d].name, name)) found = d; 

        if (found < 0) { unmapped++; continue; } 

        if (nqrel == capq) { capq = capq ? capq * 2 : 256; qrels = xrealloc(qrels, (size_t)capq * sizeof(Qrel)); } 

        qrels[nqrel].qid = qid; 

        qrels[nqrel].doc = found; 

        nqrel++; 

    } 

    fclose(f); 

    if (unmapped) printf("Note: %d qrels entr%s referred to documents not in the collection.\n", 

                         unmapped, unmapped == 1 ? "y" : "ies"); 

 

    csv = fopen("quality.csv", "w"); 

    if (!csv) { puts("Error: cannot create quality.csv."); free(qrels); free_lines(qs, nq); return; } 

    fprintf(csv, "query_number,query,relevant,returned,precision_at_k,recall_at_k,reciprocal_rank\n"); 

 

    for (i = 0; i < nq; i++) { 

        Query q; 

        Result *res; 

        int cnt = 0, rel_total = 0, hits = 0, rank_first = 0, k; 

        double p, r, rr; 

 

        for (j = 0; j < nqrel; j++) if (qrels[j].qid == i + 1) rel_total++; 

        if (rel_total == 0) { skipped++; continue; } 

        query_parse(&q, qs[i], use_stopwords); 

        res = search_index(ix, ws, &q, mode, require_all, &cnt); 

        for (k = 0; k < cnt; k++) { 

            int is_rel = 0; 

            for (j = 0; j < nqrel; j++) 

                if (qrels[j].qid == i + 1 && qrels[j].doc == res[k].doc_id) { is_rel = 1; break; } 

            if (is_rel) { 

                if (rank_first == 0) rank_first = k + 1; 

                if (k < topk) hits++; 

            } 

        } 

        free(res); 

        p = (double)hits / (double)topk; 

        r = (double)hits / (double)rel_total; 

        rr = rank_first ? 1.0 / (double)rank_first : 0.0; 

        sp += p; sr += r; smrr += rr; 

        evaluated++; 

        fprintf(csv, "%d,", i + 1); 

        fprint_csv_field(csv, qs[i]); 

        fprintf(csv, ",%d,%d,%.4f,%.4f,%.4f\n", rel_total, cnt, p, r, rr); 

    } 

    fclose(csv); 

 

    printf("\n=== Retrieval quality (K = %d, scoring = %s, %s) ===\n", topk, 

           mode == SCORE_TFIDF ? "TF-IDF" : "basic TF", require_all ? "AND" : "OR"); 

    printf("Queries in file: %d   evaluated: %d   skipped (no judgements): %d\n", nq, evaluated, skipped); 

    if (evaluated > 0) { 

        printf("Mean Precision@%d : %.4f\n", topk, sp / evaluated); 

        printf("Mean Recall@%d    : %.4f\n", topk, sr / evaluated); 

        printf("MRR               : %.4f\n", smrr / evaluated); 

        puts("Per-query values saved to quality.csv"); 

    } else { 

        puts("No query had relevance judgements; check the query numbers and document names in the qrels file."); 

    } 

    free(qrels); 

    free_lines(qs, nq); 

} 