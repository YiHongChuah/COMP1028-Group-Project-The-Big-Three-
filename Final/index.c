#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "index.h"

static unsigned long hash_str(const char *s)      /* djb2 */
{
    unsigned long h = 5381UL;
    int c;
    while ((c = (unsigned char)*s++) != 0) h = ((h << 5) + h) + (unsigned long)c;
    return h;
}

Index *index_create(size_t nbuckets)
{
    Index *ix = xmalloc(sizeof *ix);
    if (nbuckets == 0) nbuckets = 1;
    ix->buckets = xcalloc(nbuckets, sizeof(Term *));
    ix->nbuckets = nbuckets;
    ix->num_terms = ix->num_postings = ix->total_tokens = 0;
    return ix;
}

void index_free(Index *ix)
{
    size_t b;
    if (!ix) return;
    for (b = 0; b < ix->nbuckets; b++) {
        Term *t = ix->buckets[b];
        while (t) {
            Term *tn = t->next;
            Posting *p = t->head;
            while (p) { Posting *pn = p->next; free(p); p = pn; }
            free(t->word);
            free(t);
            t = tn;
        }
    }
    free(ix->buckets);
    free(ix);
}

const Term *index_find(const Index *ix, const char *word)
{
    const Term *t;
    for (t = ix->buckets[hash_str(word) % ix->nbuckets]; t; t = t->next)
        if (strcmp(t->word, word) == 0) return t;
    return NULL;
}

static Term *find_or_create(Index *ix, const char *word)
{
    size_t b = hash_str(word) % ix->nbuckets;
    Term *t;
    for (t = ix->buckets[b]; t; t = t->next)
        if (strcmp(t->word, word) == 0) return t;
    t = xmalloc(sizeof *t);
    t->word = xstrdup(word);
    t->df = 0;
    t->cf = 0;
    t->head = t->tail = NULL;
    t->next = ix->buckets[b];
    ix->buckets[b] = t;
    ix->num_terms++;
    return t;
}

static void append_posting(Index *ix, Term *t, int doc_id, int freq)
{
    Posting *p = xmalloc(sizeof *p);
    p->doc_id = doc_id;
    p->freq = freq;
    p->next = NULL;
    if (t->tail) t->tail->next = p; else t->head = p;
    t->tail = p;
    t->df++;
    t->cf += freq;
    ix->num_postings++;
    ix->total_tokens += freq;
}

Index *index_clone_list(const Index *src)
{
    Index *dst = index_create(1);
    size_t b;
    for (b = 0; b < src->nbuckets; b++) {
        const Term *t;
        for (t = src->buckets[b]; t; t = t->next) {
            Term *nt = xmalloc(sizeof *nt);
            const Posting *p;
            nt->word = xstrdup(t->word);
            nt->df = 0;
            nt->cf = 0;
            nt->head = nt->tail = NULL;
            nt->next = dst->buckets[0];
            dst->buckets[0] = nt;
            dst->num_terms++;
            for (p = t->head; p; p = p->next)
                append_posting(dst, nt, p->doc_id, p->freq);
        }
    }
    return dst;
}

int index_add_term(Index *ix, const char *word, int doc_id)
{
    Term *t = find_or_create(ix, word);
    if (t->tail && t->tail->doc_id == doc_id) {   /* same document: just count */
        t->tail->freq++;
        t->cf++;
        ix->total_tokens++;
        return 0;
    }
    append_posting(ix, t, doc_id, 1);
    return 1;
}

void index_add_posting(Index *ix, const char *word, int doc_id, int freq)
{
    append_posting(ix, find_or_create(ix, word), doc_id, freq);
}

size_t index_memory_estimate(const Index *ix)
{
    size_t bytes = sizeof *ix + ix->nbuckets * sizeof(Term *);
    size_t b;
    for (b = 0; b < ix->nbuckets; b++) {
        const Term *t;
        for (t = ix->buckets[b]; t; t = t->next)
            bytes += sizeof *t + strlen(t->word) + 1;
    }
    bytes += (size_t)ix->num_postings * sizeof(Posting);
    return bytes;
}

void index_chain_stats(const Index *ix, size_t *used_buckets, size_t *longest_chain)
{
    size_t b, used = 0, longest = 0;
    for (b = 0; b < ix->nbuckets; b++) {
        size_t len = 0;
        const Term *t;
        for (t = ix->buckets[b]; t; t = t->next) len++;
        if (len) used++;
        if (len > longest) longest = len;
    }
    *used_buckets = used;
    *longest_chain = longest;
}
