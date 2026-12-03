#include "radix.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>

static int failed = 0;

#define CHECK(cond) do { \
    if (!(cond)) { printf("FAIL: %s:%d\n", __FILE__, __LINE__); failed++; } \
} while (0)

int main(void) {
    RadixTree *t = radix_create();
    if (!t) {
        fprintf(stderr, "failed to allocate radix tree\n");
        return 1;
    }

    CHECK(radix_size(t) == 0);
    CHECK(radix_search(t, "a", 1) == NULL);

    CHECK(radix_insert(t, "hello", 5, (void*)(uintptr_t)1) == 0);
    CHECK(radix_insert(t, "world", 5, (void*)(uintptr_t)2) == 0);
    CHECK(radix_insert(t, "hell", 4, (void*)(uintptr_t)3) == 0);
    CHECK(radix_insert(t, "help", 4, (void*)(uintptr_t)4) == 0);
    CHECK(radix_insert(t, "abc", 3, (void*)(uintptr_t)5) == 0);

    CHECK(radix_size(t) == 5);

    CHECK((uintptr_t)radix_search(t, "hello", 5) == 1);
    CHECK((uintptr_t)radix_search(t, "world", 5) == 2);
    CHECK((uintptr_t)radix_search(t, "hell", 4) == 3);
    CHECK((uintptr_t)radix_search(t, "help", 4) == 4);
    CHECK((uintptr_t)radix_search(t, "abc", 3) == 5);
    CHECK(radix_search(t, "hel", 3) == NULL);
    CHECK(radix_search(t, "hellox", 6) == NULL);

    /* replace */
    CHECK(radix_insert(t, "hello", 5, (void*)(uintptr_t)99) == 0);
    CHECK((uintptr_t)radix_search(t, "hello", 5) == 99);
    CHECK(radix_size(t) == 5);

    /* delete */
    CHECK(radix_delete(t, "world", 5) == 0);
    CHECK(radix_search(t, "world", 5) == NULL);
    CHECK(radix_size(t) == 4);

    CHECK(radix_delete(t, "missing", 7) == -1);


    /* Prefix keys and embedded zero bytes are first-class keys. */
    CHECK(radix_delete(t, "hell", 4) == 0);
    CHECK(radix_search(t, "hell", 4) == NULL);
    CHECK(radix_insert(t, "hell", 4, (void*)(uintptr_t)33) == 0);
    CHECK((uintptr_t)radix_search(t, "hell", 4) == 33);
    {
        const uint8_t short_key[] = {'a', 0};
        const uint8_t long_key[] = {'a', 0, 'b'};
        CHECK(radix_insert(t, short_key, sizeof(short_key), (void*)(uintptr_t)71) == 0);
        CHECK(radix_insert(t, long_key, sizeof(long_key), (void*)(uintptr_t)72) == 0);
        CHECK((uintptr_t)radix_search(t, short_key, sizeof(short_key)) == 71);
        CHECK((uintptr_t)radix_search(t, long_key, sizeof(long_key)) == 72);
    }

    {
        const char *long_a = "abcdefghijklmnoA";
        const char *long_b = "abcdefghijklmnoB";
        CHECK(radix_insert(t, long_a, strlen(long_a), (void*)(uintptr_t)81) == 0);
        CHECK(radix_insert(t, long_b, strlen(long_b), (void*)(uintptr_t)82) == 0);
        CHECK((uintptr_t)radix_search(t, long_a, strlen(long_a)) == 81);
        CHECK((uintptr_t)radix_search(t, long_b, strlen(long_b)) == 82);
        CHECK(radix_search(t, "abcdefghijk", 11) == NULL);
        CHECK(radix_insert(t, "abcdefghijk", 11, (void *)(uintptr_t)83) == 0);
        CHECK((uintptr_t)radix_search(t, "abcdefghijk", 11) == 83);
        CHECK(radix_delete(t, "abcdefghijk", 11) == 0);
        CHECK(radix_search(t, "abcdefghijk", 11) == NULL);
        CHECK((uintptr_t)radix_search(t, long_a, strlen(long_a)) == 81);
        CHECK((uintptr_t)radix_search(t, long_b, strlen(long_b)) == 82);
    }

    /* more keys to force node growth */
    char buf[16];
    for (int i = 0; i < 40; i++) {
        int len = snprintf(buf, sizeof(buf), "key%02d", i);
        CHECK(radix_insert(t, buf, (size_t)len, (void*)(uintptr_t)(100 + i)) == 0);
    }
    CHECK(radix_size(t) == 48);

    CHECK(radix_insert(t, "null", 4, NULL) == 0);
    {
        void *value = (void *)(uintptr_t)1;
        CHECK(radix_get(t, "null", 4, &value) == 0);
        CHECK(value == NULL);
        CHECK(radix_search(t, "null", 4) == NULL);
        CHECK(radix_get(t, "missing", 7, &value) == -1);
    }
    CHECK(radix_size(t) == 49);

    for (int i = 0; i < 40; i++) {
        int len = snprintf(buf, sizeof(buf), "key%02d", i);
        CHECK((uintptr_t)radix_search(t, buf, (size_t)len) == (uintptr_t)(100 + i));
    }

    /* Force NODE4 -> NODE16 -> NODE48 -> NODE256 growth and deletion reuse. */
    {
        RadixTree *wide = radix_create();
        CHECK(wide != NULL);
        if (wide) {
            for (unsigned int i = 0; i < 256; i++) {
                uint8_t key[2] = {(uint8_t)i, 0xaa};
                CHECK(radix_insert(wide, key, sizeof(key), (void *)(uintptr_t)(i + 1)) == 0);
            }
            CHECK(radix_size(wide) == 256);
            for (unsigned int i = 0; i < 256; i++) {
                uint8_t key[2] = {(uint8_t)i, 0xaa};
                CHECK((uintptr_t)radix_search(wide, key, sizeof(key)) == (uintptr_t)(i + 1));
            }
            {
                uint8_t removed[2] = {127, 0xaa};
                CHECK(radix_delete(wide, removed, sizeof(removed)) == 0);
                CHECK(radix_search(wide, removed, sizeof(removed)) == NULL);
                CHECK(radix_insert(wide, removed, sizeof(removed), (void *)(uintptr_t)999) == 0);
                CHECK((uintptr_t)radix_search(wide, removed, sizeof(removed)) == 999);
            }
            for (unsigned int i = 0; i < 256; i++) {
                uint8_t key[2] = {(uint8_t)i, 0xaa};
                CHECK(radix_delete(wide, key, sizeof(key)) == 0);
            }
            CHECK(radix_size(wide) == 0);
            {
                uint8_t reinserted[2] = {127, 0xaa};
                CHECK(radix_search(wide, reinserted, sizeof(reinserted)) == NULL);
                CHECK(radix_insert(wide, reinserted, sizeof(reinserted), (void *)(uintptr_t)1001) == 0);
                CHECK((uintptr_t)radix_search(wide, reinserted, sizeof(reinserted)) == 1001);
            }
            radix_destroy(wide);
        }
    }

    /* Deep compressed paths must be deletable and destructible without recursion. */
    {
        const size_t key_len = 65536;
        uint8_t *long_a = malloc(key_len);
        uint8_t *long_b = malloc(key_len);
        CHECK(long_a != NULL && long_b != NULL);
        if (long_a && long_b) {
            memset(long_a, 'a', key_len);
            memcpy(long_b, long_a, key_len);
            long_b[key_len - 1] = 'b';

            RadixTree *deep = radix_create();
            CHECK(deep != NULL);
            if (deep) {
                CHECK(radix_insert(deep, long_a, key_len, (void *)(uintptr_t)1) == 0);
                CHECK(radix_insert(deep, long_b, key_len, (void *)(uintptr_t)2) == 0);
                CHECK((uintptr_t)radix_search(deep, long_a, key_len) == 1);
                CHECK((uintptr_t)radix_search(deep, long_b, key_len) == 2);
                CHECK(radix_delete(deep, long_b, key_len) == 0);
                CHECK((uintptr_t)radix_search(deep, long_a, key_len) == 1);
                CHECK(radix_size(deep) == 1);
                radix_destroy(deep);
            }

            deep = radix_create();
            CHECK(deep != NULL);
            if (deep) {
                CHECK(radix_insert(deep, long_a, key_len, (void *)(uintptr_t)1) == 0);
                CHECK(radix_insert(deep, long_b, key_len, (void *)(uintptr_t)2) == 0);
                radix_destroy(deep);
            }
        }
        free(long_a);
        free(long_b);
    }

    radix_init(t);
    CHECK(radix_size(t) == 0);
    CHECK(radix_insert(t, "reinit", 6, (void*)(uintptr_t)8) == 0);
    CHECK((uintptr_t)radix_search(t, "reinit", 6) == 8);
    radix_free(t);
    CHECK(radix_size(t) == 0);
    CHECK(radix_insert(t, "reuse", 5, (void*)(uintptr_t)7) == 0);
    CHECK((uintptr_t)radix_search(t, "reuse", 5) == 7);
    radix_destroy(t);

    if (failed == 0) {
        printf("all tests passed\n");
        return 0;
    } else {
        printf("%d checks failed\n", failed);
        return 1;
    }
}
