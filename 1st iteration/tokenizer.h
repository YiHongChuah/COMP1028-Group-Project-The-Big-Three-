/* tokenizer.h - text normalisation and tokenisation (shared by documents and queries). */ 

#ifndef TOKENIZER_H 

#define TOKENIZER_H 

 

#include <stddef.h> 

 

#define MAX_TERM_LEN 64   /* longest stored term is 63 chars (longer words are truncated) */ 

 

/* Called once per token. 'start'/'end' are byte offsets of the original word in the text. 

   Return non-zero to stop tokenising early. */ 

typedef int (*token_cb)(const char *term, size_t start, size_t end, void *ctx); 

 

/* Rule: a term is a maximal run of ASCII letters/digits, converted to lowercase. 

   Every other byte (punctuation, whitespace, non-ASCII) is a separator. 

   If use_stopwords is non-zero, words in the built-in stopword list are skipped. */ 

void tokenize(const char *text, size_t len, int use_stopwords, token_cb cb, void *ctx); 

 

int is_stopword(const char *word); 

 

#endif 