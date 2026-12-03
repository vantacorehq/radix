# radix

**A compact Adaptive Radix Tree (ART) in portable C11.**

An in-memory byte-key index with adaptive Node4, Node16, Node48, and Node256 fanout nodes.

## Features

- Insert, replace, search, and delete
- Arbitrary byte-string keys, including embedded NUL bytes
- Prefix keys and long shared prefixes
- Adaptive fanout growth through all four ART node layouts
- Reusable deletion slots, empty/unary path compaction, and explicit tree reinitialization
- Iterative deletion and destruction, safe for very deep compressed keys
- Opaque pointer values, including stored `NULL` values via `radix_get`
- No runtime dependencies

## Build and test

```sh
make test
```

The CI pipeline also runs the test suite under AddressSanitizer and UndefinedBehaviorSanitizer.

## Usage

```c
#include "radix.h"
#include <stdint.h>
#include <stdio.h>

int main(void) {
    RadixTree *tree = radix_create();
    if (tree == NULL) return 1;

    if (radix_insert(tree, "hello", 5, (void *)(uintptr_t)42) != 0) {
        radix_destroy(tree);
        return 1;
    }

    void *value = NULL;
    if (radix_get(tree, "hello", 5, &value) == 0) {
        printf("value=%zu\n", (size_t)(uintptr_t)value);
    }

    radix_destroy(tree);
    return 0;
}
```

`radix_search` is a convenience lookup that returns `NULL` for both a missing key and a key whose stored value is `NULL`. Use `radix_get` when that distinction matters: it returns 0 for any present key and writes its value through `out_value`.

Keys must have a non-zero length. Values are opaque pointers and are never freed by the tree.

## License

MIT
