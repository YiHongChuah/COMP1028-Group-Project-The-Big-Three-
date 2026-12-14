#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "bench.h"

/* ---------- helpers ---------- */

static char **load_lines(const char *path, int skip_empty, int *n)
{
    FILE *f = fopen(path, "r");
    char buf[2048], **v = NULL;
    int cnt = 0, cap = 0;
    *n = 0;
    if (!f) return NULL;
    while (fgets(buf, sizeof buf, f)) {
        if (!strchr(buf, '\n') && !feof(f)) {
            int c;
            while ((c = fgetc(f)) != '\n' && c != EOF) { }
        }
        trim(buf);
        if (skip_empty && buf[0] == '\0') continue;
        if (cnt == cap) { cap = cap ? cap * 2 : 32; v = xrealloc(v, (size_t)cap * sizeof(char *)); }
        v[cnt++] = xstrdup(buf);
    }
    fclose(f);
    if (!skip_empty) {
        /* drop trailing blank lines only, keeping internal line numbers intact */
        while (cnt > 0 && v[cnt - 1][0] == '\0') { free(v[--cnt]); }
    }
    if (cnt == 0) { free(v); return NULL; }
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

/* Average wall time per call in microseconds: repeat until >= 20 ms have elapsed so
   short queries are measured cleanly without timer noise. */
static double time_us(run_fn fn, void *ctx)
{
    double t0 = now_seconds(), t1;
    long reps = 0;
    do {
        fn(ctx);
        reps++;
        t1 = now_seconds();
    } while ((t1 - t0) < 0.02 && reps < 100000L);
    return (t1 - t0) * 1e6 / (double)reps;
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

/* ---------- benchmark (Experiment A: Linear vs B: Linked-List vs C: Hash Table) ---------- */

static void print_summary(FILE *o, const Index *ix, const Index *ll_ix, const Collection *col,
                          int nq, int agree, double sum_h, double sum_ll, double sum_l,
                          double max_h, double max_ll, double max_l, double build_secs)
{
    double avg_h  = nq ? sum_h  / nq : 0.0;
    double avg_ll = nq ? sum_ll / nq : 0.0;
    double avg_l  = nq ? sum_l  / nq : 0.0;

    fprintf(o, "\n=== Benchmark summary (basic term-frequency scoring, OR semantics) ===\n");
    fprintf(o, "Documents                     : %d\n", col->count);
    fprintf(o, "Unique indexed terms          : %ld\n", ix->num_terms);
    fprintf(o, "Posting entries               : %ld\n", ix->num_postings);
    fprintf(o, "Hash-table index memory (est) : %.2f MB (%lu buckets)\n",
            (double)index_memory_estimate(ix) / 1048576.0, (unsigned long)ix->nbuckets);
    fprintf(o, "Linked-list index memory (est): %.2f MB (1 bucket)\n",
            (double)index_memory_estimate(ll_ix) / 1048576.0);
    if (build_secs > 0)
        fprintf(o, "Index construction time       : %.4f s (last build)\n", build_secs);
    else
        fprintf(o, "Index construction time       : n/a (loaded from file)\n");
    fprintf(o, "Queries benchmarked           : %d\n", nq);
    fprintf(o, "Exp A - Linear scan           : avg %10.2f us | worst %10.2f us | throughput %8.0f q/s\n",
            avg_l, max_l, avg_l > 0 ? 1e6 / avg_l : 0.0);
    fprintf(o, "Exp B - Linked-list index     : avg %10.2f us | worst %10.2f us | throughput %8.0f q/s\n",
            avg_ll, max_ll, avg_ll > 0 ? 1e6 / avg_ll : 0.0);
    fprintf(o, "Exp C - Hash-table index      : avg %10.2f us | worst %10.2f us | throughput %8.0f q/s\n",
            avg_h, max_h, avg_h > 0 ? 1e6 / avg_h : 0.0);
    fprintf(o, "Speed-up (Hash vs Linear)     : %.1fx\n", avg_h > 0 ? avg_l / avg_h : 0.0);
    fprintf(o, "Speed-up (Hash vs LinkedList) : %.1fx\n", avg_h > 0 ? avg_ll / avg_h : 0.0);
    fprintf(o, "Speed-up (List vs Linear)     : %.1fx\n", avg_ll > 0 ? avg_l / avg_ll : 0.0);
    fprintf(o, "All 3 methods identical       : %d / %d queries\n", agree, nq);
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
    Index *ll_ix;
    double sum_h = 0, sum_ll = 0, sum_l = 0, max_h = 0, max_ll = 0, max_l = 0;
    FILE *csv, *sum;

    if (!read_line("Query file (one query per line; blank = built-in set): ", path, sizeof path)) return;
    strip_quotes(path);
    if (path[0]) {
        qs = load_lines(path, 1, &nq);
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
    puts("Loading document text for Experiment A (linear scan) and cloning Experiment B (linked-list index)...");
    for (i = 0; i < N; i++) {
        texts[i] = read_file(col->docs[i].path, &lens[i]);
        if (!texts[i]) { texts[i] = xstrdup(""); lens[i] = 0; unread++; }
    }
    if (unread) printf("Warning: %d document(s) could not be read (treated as empty).\n", unread);
    ll_ix = index_clone_list(ix);

    fprintf(csv, "query,terms,matches,hash_us,list_index_us,linear_us,speedup_hash_vs_lin,speedup_hash_vs_list,same_results\n");
    printf("\n%-3s %-22s %6s %10s %10s %11s %8s %4s\n",
           "#", "Query", "Match", "Hash(us)", "List(us)", "Linear(us)", "H/Lin", "Same");
    for (i = 0; i < nq; i++) {
        Query q;
        IdxRun hr, llr;
        LinRun lr;
        int ch, cll, cl, same;
        Result *rh, *rll, *rl;
        double uh, ull, ul;

        query_parse(&q, qs[i], use_stopwords);
        if (q.n == 0) { printf("%-3d %-22.22s (no searchable terms - skipped)\n", i + 1, qs[i]); continue; }
        hr.ix  = ix;    hr.ws  = ws; hr.q  = &q; hr.all  = 0;
        llr.ix = ll_ix; llr.ws = ws; llr.q = &q; llr.all = 0;
        lr.texts = texts; lr.lens = lens; lr.nd = N; lr.q = &q; lr.stop = use_stopwords; lr.all = 0;

        rh  = search_index(ix, ws, &q, SCORE_BASIC, 0, &ch);
        rll = search_index(ll_ix, ws, &q, SCORE_BASIC, 0, &cll);
        rl  = search_linear(texts, lens, N, &q, use_stopwords, 0, &cl);
        same = same_topk(rh, ch, rl, cl, topk) && same_topk(rh, ch, rll, cll, topk);
        free(rh);
        free(rll);
        free(rl);

        uh  = time_us(run_idx, &hr);
        ull = time_us(run_idx, &llr);
        ul  = time_us(run_lin, &lr);
        sum_h += uh; sum_ll += ull; sum_l += ul;
        if (uh  > max_h)  max_h  = uh;
        if (ull > max_ll) max_ll = ull;
        if (ul  > max_l)  max_l  = ul;
        agree += same;
        ran++;
        printf("%-3d %-22.22s %6d %10.2f %10.2f %11.2f %7.1fx %4s\n",
               i + 1, qs[i], ch, uh, ull, ul, uh > 0 ? ul / uh : 0.0, same ? "yes" : "NO");
        fprint_csv_field(csv, qs[i]);
        fprintf(csv, ",%d,%d,%.3f,%.3f,%.3f,%.2f,%.2f,%d\n",
                q.n, ch, uh, ull, ul,
                uh > 0 ? ul / uh : 0.0,
                uh > 0 ? ull / uh : 0.0,
                same);
    }
    fclose(csv);

    print_summary(stdout, ix, ll_ix, col, ran, agree, sum_h, sum_ll, sum_l,
                  max_h, max_ll, max_l, build_secs);
    sum = fopen("benchmark_summary.txt", "w");
    if (sum) {
        print_summary(sum, ix, ll_ix, col, ran, agree, sum_h, sum_ll, sum_l,
                      max_h, max_ll, max_l, build_secs);
        fclose(sum);
        puts("Saved benchmark.csv and benchmark_summary.txt");
    }
    index_free(ll_ix);
    for (i = 0; i < N; i++) free(texts[i]);
    free(texts);
    free(lens);
    free_lines(qs, nq);
}

/* ---------- retrieval quality (Precision@K, Recall@K, MRR) ---------- */

typedef struct { int qid; int doc; } Qrel;

static int parse_all_digits(const char *s, size_t len, long *val)
{
    size_t i;
    long v = 0;
    if (len == 0) return 0;
    for (i = 0; i < len; i++) {
        if (!isdigit((unsigned char)s[i])) return 0;
        if (v > 100000000L) return 0;
        v = v * 10 + (s[i] - '0');
    }
    *val = v;
    return 1;
}

static int base_matches(const char *docbase, const char *keybase)
{
    size_t kl = strlen(keybase), dl = strlen(docbase);
    const char *dot;
    long dv, kv;
    if (strcmp(docbase, keybase) == 0) return 1;
    /* allow key to omit extension: "12" matches "12.txt" */
    if (dl > kl && strncmp(docbase, keybase, kl) == 0 && docbase[kl] == '.'
        && strchr(docbase + kl + 1, '.') == NULL)
        return 1;
    /* allow numeric stems with leading zeros: "12" matches "0012.txt" */
    dot = strrchr(docbase, '.');
    if (parse_all_digits(docbase, dot ? (size_t)(dot - docbase) : dl, &dv) &&
        parse_all_digits(keybase, kl, &kv) && dv == kv)
        return 1;
    return 0;
}

static int path_suffix_eq(const char *path, size_t plen, const char *dir, size_t dlen)
{
    size_t i;
    if (dlen > plen) return 0;
    if (dlen < plen && path[plen - dlen - 1] != '/' && path[plen - dlen - 1] != '\\')
        return 0;
    for (i = 0; i < dlen; i++) {
        char a = path[plen - dlen + i];
        char b = dir[i];
        if (a == '\\') a = '/';
        if (b == '\\') b = '/';
        if (tolower((unsigned char)a) != tolower((unsigned char)b)) return 0;
    }
    return 1;
}

static int name_matches(const char *docpath, const char *key)
{
    const char *kbase = base_name(key);
    const char *dbase = base_name(docpath);
    if (!base_matches(dbase, kbase)) return 0;
    /* If key includes a subfolder (e.g. "football/001.txt"), verify the parent path matches too. */
    if (kbase > key) {
        size_t kdlen = (size_t)(kbase - key);
        size_t ddlen = (size_t)(dbase - docpath);
        while (kdlen > 0 && (key[kdlen - 1] == '/' || key[kdlen - 1] == '\\')) kdlen--;
        while (ddlen > 0 && (docpath[ddlen - 1] == '/' || docpath[ddlen - 1] == '\\')) ddlen--;
        if (kdlen > 0) return path_suffix_eq(docpath, ddlen, key, kdlen);
    }
    return 1;
}

/* Checks if a line is tab-separated "<positive_int>\t<query_text>". */
static int parse_tsv_query(const char *line, int *qid_out, const char **text_out)
{
    const char *tab = strchr(line, '\t');
    char *end;
    long v;
    if (!tab || tab == line) return 0;
    v = strtol(line, &end, 10);
    if (end != tab || v <= 0) return 0;
    *qid_out = (int)v;
    *text_out = tab + 1;
    return 1;
}

void quality_run(const Index *ix, Workspace *ws, const Collection *col, int use_stopwords,
                 int topk, ScoreMode mode, int require_all)
{
    char qpath[512], rpath[512], buf[1024], name[256], iter[64];
    char **qs;
    int nq, i, j, nqrel = 0, capq = 0, unmapped = 0, dupes = 0, evaluated = 0, skipped = 0;
    int all_tsv = 1, non_empty = 0;
    Qrel *qrels = NULL;
    FILE *f, *csv;
    double sp = 0, sr = 0, smrr = 0;

    if (!read_line("Query file (one query per line, or 'qid<TAB>query'): ", qpath, sizeof qpath)) return;
    if (!read_line("Qrels file (2-col, 3-col, or 4-col TREC format): ", rpath, sizeof rpath)) return;
    strip_quotes(qpath);
    strip_quotes(rpath);
    qs = load_lines(qpath, 0, &nq);
    if (!qs) { puts("Error: cannot read the query file, or it contains no queries."); return; }
    f = fopen(rpath, "r");
    if (!f) { puts("Error: cannot open the qrels file."); free_lines(qs, nq); return; }

    /* Detect whether every non-empty line in the query file uses explicit "qid<TAB>text". */
    for (i = 0; i < nq; i++) {
        int qid_tmp;
        const char *txt_tmp;
        if (qs[i][0] == '\0') continue;
        non_empty++;
        if (!parse_tsv_query(qs[i], &qid_tmp, &txt_tmp)) { all_tsv = 0; break; }
    }
    if (non_empty == 0) all_tsv = 0;

    while (fgets(buf, sizeof buf, f)) {
        int qid = 0, rel = 1, got, d, found = -1, exists = 0;
        if (!strchr(buf, '\n') && !feof(f)) {
            int c;
            while ((c = fgetc(f)) != '\n' && c != EOF) { }
        }
        /* Support 4-col TREC ("qid iter doc rel"), 3-col ("qid doc rel"), and 2-col ("qid doc"). */
        if (sscanf(buf, "%d %63s %255s %d", &qid, iter, name, &rel) == 4) {
            got = 4;
        } else if (sscanf(buf, "%d %255s %d", &qid, name, &rel) == 3) {
            got = 3;
        } else if (sscanf(buf, "%d %255s", &qid, name) == 2) {
            got = 2;
            rel = 1;
        } else {
            continue;
        }
        if (got >= 3 && rel < 1) continue;           /* judged not relevant (0 or -1) */
        for (d = 0; d < col->count && found < 0; d++)
            if (name_matches(col->docs[d].path, name)) found = d;
        if (found < 0) { unmapped++; continue; }

        /* Deduplicate (qid, doc) pairs so Recall@K is never distorted by duplicate qrels rows. */
        for (j = 0; j < nqrel; j++)
            if (qrels[j].qid == qid && qrels[j].doc == found) { exists = 1; break; }
        if (exists) { dupes++; continue; }

        if (nqrel == capq) { capq = capq ? capq * 2 : 256; qrels = xrealloc(qrels, (size_t)capq * sizeof(Qrel)); }
        qrels[nqrel].qid = qid;
        qrels[nqrel].doc = found;
        nqrel++;
    }
    fclose(f);
    if (unmapped) printf("Note: %d qrels entr%s referred to documents not in the collection.\n",
                         unmapped, unmapped == 1 ? "y" : "ies");
    if (dupes) printf("Note: %d duplicate qrels entr%s ignored.\n",
                      dupes, dupes == 1 ? "y" : "ies");

    csv = fopen("quality.csv", "w");
    if (!csv) { puts("Error: cannot create quality.csv."); free(qrels); free_lines(qs, nq); return; }
    fprintf(csv, "query_number,query,relevant,returned,precision_at_k,recall_at_k,reciprocal_rank\n");

    for (i = 0; i < nq; i++) {
        Query q;
        Result *res;
        int qid = i + 1;
        const char *qtext = qs[i];
        int cnt = 0, rel_total = 0, hits = 0, rank_first = 0, k;
        double p, r, rr;

        if (all_tsv) {
            if (qs[i][0] == '\0') continue;
            parse_tsv_query(qs[i], &qid, &qtext);
        }
        for (j = 0; j < nqrel; j++) if (qrels[j].qid == qid) rel_total++;
        if (rel_total == 0) { skipped++; continue; }
        query_parse(&q, qtext, use_stopwords);
        res = search_index(ix, ws, &q, mode, require_all, &cnt);
        for (k = 0; k < cnt; k++) {
            int is_rel = 0;
            for (j = 0; j < nqrel; j++)
                if (qrels[j].qid == qid && qrels[j].doc == res[k].doc_id) { is_rel = 1; break; }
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
        fprintf(csv, "%d,", qid);
        fprint_csv_field(csv, qtext);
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
