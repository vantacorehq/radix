#include "radix.h"

#include <stdlib.h>
#include <string.h>

/*
 * Adaptive Radix Tree (ART)
 * Node types grow with fanout: 4 -> 16 -> 48 -> 256
 * Path compression via partial key prefix.
 */

enum {
    NODE4   = 0,
    NODE16  = 1,
    NODE48  = 2,
    NODE256 = 3,
    LEAF    = 4
};

typedef struct Node Node;

struct Node {
    uint8_t  type;
    uint16_t num_children;
    uint32_t prefix_len;
    uint8_t  prefix[8];          /* one compressed-path chunk (max 8 bytes) */
    Node    *terminal;
};

typedef struct {
    Node     node;
    uint8_t  keys[4];
    Node    *children[4];
} Node4;

typedef struct {
    Node     node;
    uint8_t  keys[16];
    Node    *children[16];
} Node16;

typedef struct {
    Node     node;
    uint8_t  keys[256];          /* index -> child slot, 0xff = empty */
    Node    *children[48];
} Node48;

typedef struct {
    Node     node;
    Node    *children[256];
} Node256;

typedef struct {
    Node     node;
    void    *value;
    size_t   key_len;
    uint8_t  key[];              /* flexible array, full key stored in leaf */
} Leaf;

struct RadixTree {
    Node   *root;
    size_t  size;
};

static Node *alloc_node4(void) {
    Node4 *n = calloc(1, sizeof(Node4));
    if (n) n->node.type = NODE4;
    return (Node *)n;
}

static Node *alloc_node16(void) {
    Node16 *n = calloc(1, sizeof(Node16));
    if (n) n->node.type = NODE16;
    return (Node *)n;
}

static Node *alloc_node48(void) {
    Node48 *n = calloc(1, sizeof(Node48));
    if (n) {
        n->node.type = NODE48;
        memset(n->keys, 0xff, 256);
    }
    return (Node *)n;
}

static Node *alloc_node256(void) {
    Node256 *n = calloc(1, sizeof(Node256));
    if (n) n->node.type = NODE256;
    return (Node *)n;
}

static Leaf *alloc_leaf(const void *key, size_t key_len, void *value) {
    if (key_len > SIZE_MAX - sizeof(Leaf)) return NULL;
    Leaf *l = malloc(sizeof(Leaf) + key_len);
    if (!l) return NULL;
    l->node.type = LEAF;
    l->node.num_children = 0;
    l->node.prefix_len = 0;
    l->value = value;
    l->key_len = key_len;
    memcpy(l->key, key, key_len);
    return l;
}

static void free_node(Node *n) {
    if (!n) return;
    if (n->type == LEAF) {
        free(n);
        return;
    }

    free_node(n->terminal);
    if (n->type == NODE4) {
        Node4 *n4 = (Node4 *)n;
        for (int i = 0; i < n4->node.num_children; i++)
            free_node(n4->children[i]);
    } else if (n->type == NODE16) {
        Node16 *n16 = (Node16 *)n;
        for (int i = 0; i < n16->node.num_children; i++)
            free_node(n16->children[i]);
    } else if (n->type == NODE48) {
        Node48 *n48 = (Node48 *)n;
        for (int i = 0; i < 48; i++)
            if (n48->children[i]) free_node(n48->children[i]);
    } else if (n->type == NODE256) {
        Node256 *n256 = (Node256 *)n;
        for (int i = 0; i < 256; i++)
            if (n256->children[i]) free_node(n256->children[i]);
    }
    free(n);
}

RadixTree *radix_create(void) {
    RadixTree *tree = calloc(1, sizeof(*tree));
    return tree;
}

void radix_destroy(RadixTree *t) {
    if (!t) return;
    radix_free(t);
    free(t);
}

void radix_init(RadixTree *t) {
    if (!t) return;
    radix_free(t);
}

void radix_free(RadixTree *t) {
    if (!t) return;
    free_node(t->root);
    t->root = NULL;
    t->size = 0;
}

size_t radix_size(const RadixTree *t) {
    return t ? t->size : 0;
}

static int check_prefix(const Node *n, const uint8_t *key, size_t key_len, size_t depth) {
    if (n->prefix_len > 8) return -1;
    size_t max = n->prefix_len;
    for (size_t i = 0; i < max && depth + i < key_len; i++) {
        if (n->prefix[i] != key[depth + i]) return (int)i;
    }
    if (n->prefix_len > 8) {
        /* truncated prefix — full check only possible via leaf */
        return (int)(n->prefix_len < key_len - depth ? n->prefix_len : key_len - depth);
    }
    return (int)n->prefix_len;
}

static Node **find_child(Node *n, uint8_t c) {
    if (n->type == NODE4) {
        Node4 *n4 = (Node4 *)n;
        for (int i = 0; i < n4->node.num_children; i++)
            if (n4->keys[i] == c) return &n4->children[i];
    } else if (n->type == NODE16) {
        Node16 *n16 = (Node16 *)n;
        for (int i = 0; i < n16->node.num_children; i++)
            if (n16->keys[i] == c) return &n16->children[i];
    } else if (n->type == NODE48) {
        Node48 *n48 = (Node48 *)n;
        if (n48->keys[c] != 0xff) return &n48->children[n48->keys[c]];
    } else if (n->type == NODE256) {
        Node256 *n256 = (Node256 *)n;
        if (n256->children[c]) return &n256->children[c];
    }
    return NULL;
}

static int add_child(Node **ref, uint8_t c, Node *child);

static int grow_node(Node **ref) {
    Node *old = *ref;

    if (old->type == NODE4 && old->num_children == 4) {
        Node16 *n16 = (Node16 *)alloc_node16();
        if (!n16) return -1;
        Node4 *n4 = (Node4 *)old;
        n16->node.prefix_len = n4->node.prefix_len;
        memcpy(n16->node.prefix, n4->node.prefix, 8);
        n16->node.terminal = n4->node.terminal;
        n16->node.num_children = 4;
        for (int i = 0; i < 4; i++) {
            n16->keys[i] = n4->keys[i];
            n16->children[i] = n4->children[i];
        }
        *ref = (Node *)n16;
        free(n4);
    } else if (old->type == NODE16 && old->num_children == 16) {
        Node48 *n48 = (Node48 *)alloc_node48();
        if (!n48) return -1;
        Node16 *n16 = (Node16 *)old;
        n48->node.prefix_len = n16->node.prefix_len;
        memcpy(n48->node.prefix, n16->node.prefix, 8);
        n48->node.terminal = n16->node.terminal;
        n48->node.num_children = 16;
        for (int i = 0; i < 16; i++) {
            n48->keys[n16->keys[i]] = (uint8_t)i;
            n48->children[i] = n16->children[i];
        }
        *ref = (Node *)n48;
        free(n16);
    } else if (old->type == NODE48 && old->num_children == 48) {
        Node256 *n256 = (Node256 *)alloc_node256();
        if (!n256) return -1;
        Node48 *n48 = (Node48 *)old;
        n256->node.prefix_len = n48->node.prefix_len;
        memcpy(n256->node.prefix, n48->node.prefix, 8);
        n256->node.terminal = n48->node.terminal;
        n256->node.num_children = 48;
        for (int i = 0; i < 256; i++) {
            if (n48->keys[i] != 0xff)
                n256->children[i] = n48->children[n48->keys[i]];
        }
        *ref = (Node *)n256;
        free(n48);
    }
    return 0;
}

static int add_child(Node **ref, uint8_t c, Node *child) {
    Node *n = *ref;

    if ((n->type == NODE4 && n->num_children == 4) ||
        (n->type == NODE16 && n->num_children == 16) ||
        (n->type == NODE48 && n->num_children == 48)) {
        if (grow_node(ref) != 0) return -1;
        n = *ref;
    }

    if (n->type == NODE4) {
        Node4 *n4 = (Node4 *)n;
        int i = n4->node.num_children;
        /* keep keys sorted for ordered iteration */
        while (i > 0 && n4->keys[i-1] > c) {
            n4->keys[i] = n4->keys[i-1];
            n4->children[i] = n4->children[i-1];
            i--;
        }
        n4->keys[i] = c;
        n4->children[i] = child;
        n4->node.num_children++;
        return 0;
    } else if (n->type == NODE16) {
        Node16 *n16 = (Node16 *)n;
        int i = n16->node.num_children;
        while (i > 0 && n16->keys[i-1] > c) {
            n16->keys[i] = n16->keys[i-1];
            n16->children[i] = n16->children[i-1];
            i--;
        }
        n16->keys[i] = c;
        n16->children[i] = child;
        n16->node.num_children++;
        return 0;
    } else if (n->type == NODE48) {
        Node48 *n48 = (Node48 *)n;
        int slot = n48->node.num_children;
        n48->children[slot] = child;
        n48->keys[c] = (uint8_t)slot;
        n48->node.num_children++;
        return 0;
    } else if (n->type == NODE256) {
        Node256 *n256 = (Node256 *)n;
        n256->children[c] = child;
        n256->node.num_children++;
        return 0;
    }
    return -1;
}


static int remove_child(Node *n, uint8_t key) {
    if (n->type == NODE4) {
        Node4 *node = (Node4 *)n;
        for (size_t i = 0; i < node->node.num_children; i++) {
            if (node->keys[i] == key) {
                for (size_t j = i + 1; j < node->node.num_children; j++) {
                    node->keys[j - 1] = node->keys[j];
                    node->children[j - 1] = node->children[j];
                }
                node->node.num_children--;
                return 0;
            }
        }
    } else if (n->type == NODE16) {
        Node16 *node = (Node16 *)n;
        for (size_t i = 0; i < node->node.num_children; i++) {
            if (node->keys[i] == key) {
                for (size_t j = i + 1; j < node->node.num_children; j++) {
                    node->keys[j - 1] = node->keys[j];
                    node->children[j - 1] = node->children[j];
                }
                node->node.num_children--;
                return 0;
            }
        }
    } else if (n->type == NODE48) {
        Node48 *node = (Node48 *)n;
        uint8_t slot = node->keys[key];
        if (slot == 0xff) return -1;
        uint8_t last = (uint8_t)(node->node.num_children - 1);
        node->keys[key] = 0xff;
        if (slot != last) {
            node->children[slot] = node->children[last];
            for (size_t i = 0; i < 256; i++) {
                if (node->keys[i] == last) {
                    node->keys[i] = slot;
                    break;
                }
            }
        }
        node->children[last] = NULL;
        node->node.num_children--;
        return 0;
    } else if (n->type == NODE256) {
        Node256 *node = (Node256 *)n;
        if (!node->children[key]) return -1;
        node->children[key] = NULL;
        node->node.num_children--;
        return 0;
    }
    return -1;
}

static Node *make_prefix_chain(const uint8_t *prefix, size_t len, Node **tail) {
    Node *root = alloc_node4();
    if (!root) return NULL;
    Node *current = root;
    size_t offset = 0;
    while (len - offset > 8) {
        current->prefix_len = 8;
        memcpy(current->prefix, prefix + offset, 8);
        Node *next = alloc_node4();
        if (!next) {
            free_node(root);
            return NULL;
        }
        add_child(&current, prefix[offset + 8], next);
        offset += 9;
        current = next;
    }
    current->prefix_len = (uint32_t)(len - offset);
    if (len > offset) {
        memcpy(current->prefix, prefix + offset, len - offset);
    }
    *tail = current;
    return root;
}

static int leaf_matches(const Leaf *l, const uint8_t *key, size_t key_len) {
    if (l->key_len != key_len) return 0;
    return memcmp(l->key, key, key_len) == 0;
}

int radix_get(const RadixTree *t, const void *key, size_t key_len, void **out_value) {
    if (!out_value) return -1;
    *out_value = NULL;
    if (!t || !key || key_len == 0) return -1;
    const uint8_t *k = key;
    Node *n = t->root;
    size_t depth = 0;

    while (n) {
        if (n->type == LEAF) {
            Leaf *leaf = (Leaf *)n;
            if (!leaf_matches(leaf, k, key_len)) return -1;
            *out_value = leaf->value;
            return 0;
        }

        if (n->prefix_len) {
            int matched = check_prefix(n, k, key_len, depth);
            if ((uint32_t)matched != n->prefix_len) return -1;
            depth += n->prefix_len;
        }

        if (depth == key_len) {
            if (!n->terminal) return -1;
            Leaf *terminal = (Leaf *)n->terminal;
            if (!leaf_matches(terminal, k, key_len)) return -1;
            *out_value = terminal->value;
            return 0;
        }

        Node **child = find_child(n, k[depth]);
        if (!child) return -1;
        n = *child;
        depth++;
    }
    return -1;
}

void *radix_search(const RadixTree *t, const void *key, size_t key_len) {
    void *value = NULL;
    return radix_get(t, key, key_len, &value) == 0 ? value : NULL;
}

static Leaf *make_leaf(const void *key, size_t key_len, void *value) {
    return alloc_leaf(key, key_len, value);
}

int radix_insert(RadixTree *t, const void *key, size_t key_len, void *value) {
    if (!t || !key || key_len == 0) return -1;
    const uint8_t *k = key;

    if (!t->root) {
        Leaf *l = make_leaf(key, key_len, value);
        if (!l) return -1;
        t->root = (Node *)l;
        t->size = 1;
        return 0;
    }

    Node **ref = &t->root;
    Node *n = t->root;
    size_t depth = 0;

    while (n) {
        if (n->type == LEAF) {
            Leaf *old = (Leaf *)n;

            if (leaf_matches(old, k, key_len)) {
                old->value = value;   /* replace */
                return 0;
            }

            /* split: create a new internal node */
            Leaf *nl = make_leaf(key, key_len, value);
            if (!nl) return -1;

            size_t i = 0;
            size_t max = old->key_len < key_len ? old->key_len : key_len;
            while (i < max && old->key[i] == k[i]) i++;
            if (i < depth) {
                free(nl);
                return -1;
            }

            Node *tail = NULL;
            Node *new_node = make_prefix_chain(k + depth, i - depth, &tail);
            if (!new_node) {
                free(nl);
                return -1;
            }
            if (i == old->key_len) tail->terminal = (Node *)old;
            else add_child(&tail, old->key[i], (Node *)old);
            if (i == key_len) tail->terminal = (Node *)nl;
            else add_child(&tail, k[i], (Node *)nl);
            *ref = new_node;

            t->size++;
            return 0;
        }

        /* internal node */
        if (n->prefix_len) {
            int matched = check_prefix(n, k, key_len, depth);
            if ((uint32_t)matched != n->prefix_len) {
                /* mismatch in compressed path — split the node */
                Node *split_node = alloc_node4();
                if (!split_node) return -1;
                Node4 *split = (Node4 *)split_node;
                Leaf *nl = make_leaf(key, key_len, value);
                if (!nl) {
                    free(split);
                    return -1;
                }

                split->node.prefix_len = (uint32_t)matched;
                memcpy(split->node.prefix, n->prefix, matched > 8 ? 8 : matched);
                uint8_t old_byte = n->prefix[matched];
                uint32_t remaining = n->prefix_len - (uint32_t)matched - 1;
                memmove(n->prefix, n->prefix + matched + 1, remaining > 8 ? 8 : remaining);
                n->prefix_len = remaining;
                if (add_child(&split_node, old_byte, n) != 0) {
                    free_node(split_node);
                    free(nl);
                    return -1;
                }
                if (depth + (size_t)matched == key_len) split->node.terminal = (Node *)nl;
                else if (add_child(&split_node, k[depth + (size_t)matched], (Node *)nl) != 0) {
                    free_node(split_node);
                    free(nl);
                    return -1;
                }
                *ref = split_node;

                t->size++;
                return 0;
            }
            depth += n->prefix_len;
        }

        if (depth == key_len) {
            if (n->terminal) {
                ((Leaf *)n->terminal)->value = value;
                return 0;
            }
            Leaf *nl = make_leaf(key, key_len, value);
            if (!nl) return -1;
            n->terminal = (Node *)nl;
            t->size++;
            return 0;
        }

        Node **child = find_child(n, k[depth]);
        if (!child) {
            Leaf *nl = make_leaf(key, key_len, value);
            if (!nl) return -1;
            if (add_child(ref, k[depth], (Node *)nl) != 0) {
                free(nl);
                return -1;
            }
            t->size++;
            return 0;
        }

        ref = child;
        n = *child;
        depth++;
    }

    return -1;
}

int radix_delete(RadixTree *t, const void *key, size_t key_len) {
    if (!t || !key || key_len == 0 || !t->root) return -1;

    /* Simple version: search and null out. Full path compression shrink
       is left for a later pass. For many workloads this is enough. */
    const uint8_t *k = key;
    Node *parent = NULL;
    uint8_t parent_key = 0;
    Node *n = t->root;
    size_t depth = 0;
    while (n) {
        if (n->type == LEAF) {
            Leaf *l = (Leaf *)n;
            if (!leaf_matches(l, k, key_len)) return -1;

            if (parent) {
                if (remove_child(parent, parent_key) != 0) return -1;
            } else {
                t->root = NULL;
            }
            free(l);
            t->size--;
            return 0;
        }

        if (n->prefix_len) {
            int matched = check_prefix(n, k, key_len, depth);
            if ((uint32_t)matched != n->prefix_len) return -1;
            depth += n->prefix_len;
        }

        if (depth == key_len) {
            if (!n->terminal) return -1;
            free_node(n->terminal);
            n->terminal = NULL;
            t->size--;
            return 0;
        }

        Node **child = find_child(n, k[depth]);
        if (!child) return -1;
        parent = n;
        parent_key = k[depth];
        n = *child;
        depth++;
    }
    return -1;
}
