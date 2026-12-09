#include <ctype.h> 

#include <stdlib.h> 

#include <string.h> 

#include "tokenizer.h" 

 

/* Small deterministic English stopword list (sorted at first use so bsearch is valid). */ 

static const char *stopwords[] = { 

    "a", "about", "after", "all", "also", "an", "and", "any", "are", "as", "at", 

    "be", "because", "been", "but", "by", "can", "could", "did", "do", "does", 

    "for", "from", "had", "has", "have", "he", "her", "his", "how", "i", "if", 

    "in", "into", "is", "it", "its", "just", "may", "me", "more", "most", "my", 

    "no", "not", "of", "on", "one", "only", "or", "other", "our", "out", "over", 

    "she", "so", "some", "such", "than", "that", "the", "their", "them", "then", 

    "there", "these", "they", "this", "to", "up", "was", "we", "were", "what", 

    "when", "which", "who", "will", "with", "would", "you", "your" 

}; 

static int stopwords_sorted = 0; 

 

static int cmp_sw(const void *a, const void *b) 

{ 

    return strcmp(*(const char *const *)a, *(const char *const *)b); 

} 

 

static int cmp_key(const void *key, const void *elem) 

{ 

    return strcmp((const char *)key, *(const char *const *)elem); 

} 

 

int is_stopword(const char *word) 

{ 

    size_t n = sizeof stopwords / sizeof stopwords[0]; 

    if (!stopwords_sorted) { 

        qsort(stopwords, n, sizeof stopwords[0], cmp_sw); 

        stopwords_sorted = 1; 

    } 

    return bsearch(word, stopwords, n, sizeof stopwords[0], cmp_key) != NULL; 

} 

 

void tokenize(const char *text, size_t len, int use_stopwords, token_cb cb, void *ctx) 

{ 

    char buf[MAX_TERM_LEN]; 

    size_t i = 0; 

 

    while (i < len) { 

        size_t start, n = 0; 

        if (!isalnum((unsigned char)text[i])) { i++; continue; } 

        start = i; 

        while (i < len && isalnum((unsigned char)text[i])) { 

            if (n < MAX_TERM_LEN - 1) buf[n++] = (char)tolower((unsigned char)text[i]); 

            i++; 

        } 

        buf[n] = '\0'; 

        if (use_stopwords && is_stopword(buf)) continue; 

        if (cb(buf, start, i, ctx)) return; 

    } 

} 