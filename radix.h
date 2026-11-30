#ifndef RADIX_H
#define RADIX_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RadixTree RadixTree;

RadixTree *radix_create(void);
void     radix_destroy(RadixTree *t);
void     radix_init(RadixTree *t);
void     radix_free(RadixTree *t);

/* Returns 0 on success, -1 on out of memory or invalid args. */
int      radix_insert(RadixTree *t, const void *key, size_t key_len, void *value);

/* Convenience lookup. NULL means either not found or a stored NULL value. */
void    *radix_search(const RadixTree *t, const void *key, size_t key_len);

/* Returns 0 when found (including a stored NULL value), -1 otherwise. */
int      radix_get(const RadixTree *t, const void *key, size_t key_len, void **out_value);

/* Returns 0 if deleted, -1 if not found. */
int      radix_delete(RadixTree *t, const void *key, size_t key_len);

/* Number of keys currently stored. */
size_t   radix_size(const RadixTree *t);

#ifdef __cplusplus
}
#endif

#endif
