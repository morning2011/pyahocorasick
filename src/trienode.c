/*
    This is part of pyahocorasick Python module.

    Trie implementation

    Author    : Wojciech Muła, wojciech_mula@poczta.onet.pl
    WWW       : http://0x80.pl
    License   : BSD-3-Clause (see LICENSE)
*/

#include "trienode.h"


/*
    Auxiliary hash index for nodes with many children.

    The children of every node are kept in an insertion-ordered `next`
    array; that order is part of the observable iteration order and of the
    serialization format, so it must not change. However, a plain linear
    scan over `next` is O(n) per lookup, which makes searching texts with
    a wide alphabet (e.g. tens of thousands of distinct Unicode characters)
    prohibitively slow: the root alone has one child per alphabet letter.

    To keep lookups constant-time without touching `next`, nodes whose
    child count reaches TRIENODE_HASH_THRESHOLD get an open-addressing
    index that maps a letter to the position of its entry in `next`.
    The index is purely a runtime acceleration structure: it is never
    serialized and is rebuilt when an automaton is loaded.
*/

#define TRIENODE_HASH_THRESHOLD 16

/* number of slots in the index for a node with `n` children. The table is
   kept at or below a 0.75 load factor (which keeps linear probing fast) and
   is never smaller than the child count, so there is always a free slot and
   unsuccessful lookups terminate. Capacity is rounded up to a small multiple
   of 32: this keeps it a pure function of `n` (lookups can recompute it
   without storing it), yet rebuilds happen only once per ~24 inserts instead
   of on every one, avoiding quadratic construction. Returns 0 when the node
   is too wide for a 32-bit slot table to be meaningful. */
#define TRIENODE_INDEX_ALIGN 32

static uint32_t
trienode_index_capacity_for(const uint32_t n) {
    const size_t needed = ((size_t)n * 4 + 2) / 3;  // ceil(n / 0.75)
    const size_t aligned = (needed + TRIENODE_INDEX_ALIGN - 1)
                           & ~(size_t)(TRIENODE_INDEX_ALIGN - 1);

    // slot tables are addressed with 32-bit arithmetic
    if (aligned >= UINT32_MAX)
        return 0;

    return (uint32_t)aligned;
}

/* indexes store the position of a child in the `next` array; 16-bit entries
   are used whenever the child count fits, halving the index memory */
static inline size_t
trienode_index_entry_size(const uint32_t n) {
    return (n <= UINT16_MAX) ? sizeof(uint16_t) : sizeof(uint32_t);
}

/* All index accessors take the *current* child count `n`, because it
   determines both the capacity (via trienode_index_capacity_for) and the
   entry width. The invariant maintained by trienode_set_next and
   trienode_unset_next_pointer is that whenever node->index != NULL the
   table was built for exactly the node's current `n`. */

static inline uint32_t
trienode_index_get(const void* index, const uint32_t n, const uint32_t slot) {
    if (n <= UINT16_MAX)
        return ((const uint16_t*)index)[slot];
    else
        return ((const uint32_t*)index)[slot];
}

static inline void
trienode_index_put(void* index, const uint32_t n, const uint32_t slot,
                   const uint32_t value) {
    if (n <= UINT16_MAX)
        ((uint16_t*)index)[slot] = (uint16_t)value;
    else
        ((uint32_t*)index)[slot] = value;
}

static inline uint32_t
trienode_letter_hash(const TRIE_LETTER_TYPE letter) {
    // Fibonacci hashing; only the high bits are used via fast modulo below,
    // and the multiplicative mix spreads low-character-code inputs well.
    return (uint32_t)letter * 2654435761u;
}

/* map a 32-bit hash to [0, capacity) without an integer division */
static inline uint32_t
trienode_index_start(const uint32_t hash, const uint32_t capacity) {
    return (uint32_t)(((uint64_t)hash * (uint64_t)capacity) >> 32);
}

static void
trienode_index_insert(void* index, const uint32_t capacity, const uint32_t n,
                      const Pair* next, const uint32_t position) {
    uint32_t slot = trienode_index_start(
        trienode_letter_hash(next[position].letter), capacity);

    while (trienode_index_get(index, n, slot) != 0) {
        slot += 1;
        if (slot == capacity)
            slot = 0;
    }

    // stored as position + 1 so that zero means "empty slot"
    trienode_index_put(index, n, slot, position + 1);
}

/* build a fresh index for `n` children stored in `next`; returns NULL if
   the node is small enough not to need one or on allocation failure */
static void*
trienode_index_create(const Pair* next, const uint32_t n) {
    void* index;
    uint32_t capacity;
    uint32_t i;

    if (n < TRIENODE_HASH_THRESHOLD)
        return NULL;

    capacity = trienode_index_capacity_for(n);
    if (capacity == 0)
        return NULL;

    index = memory_alloc((Py_ssize_t)trienode_index_size(n));
    if (UNLIKELY(index == NULL))
        return NULL;

    memset(index, 0, trienode_index_size(n));
    for (i=0; i < n; i++)
        trienode_index_insert(index, capacity, n, next, i);

    return index;
}


static size_t PURE
trienode_index_size(const uint32_t n) {
    if (n < TRIENODE_HASH_THRESHOLD)
        return 0;

    return (size_t)trienode_index_capacity_for(n) * trienode_index_entry_size(n);
}


/* (re)build the auxiliary index of a single node from its current children;
   used after deserialization, where nodes are populated wholesale */
static void
trienode_index_rebuild(TrieNode* node) {
    void* index;

    ASSERT(node);

    index = trienode_index_create((const Pair*)node->next, node->n);
    if (node->index)
        memory_free(node->index);

    node->index = index;
}


static TrieNode*
trienode_new(const char eow) {
    TrieNode* node = (TrieNode*)memory_alloc(sizeof(TrieNode));
    if (node) {
        node->output.integer = 0;
        node->output.object = NULL;
        node->fail      = NULL;

        node->n     = 0;
        node->eow       = eow;
        node->next  = NULL;
        node->index = NULL;
    }

    return node;
}

static void
trienode_free(TrieNode* node) {

    ASSERT(node);

    if (node->n > 0) {
        memory_free(node->next);
    }

    if (node->index) {
        memory_free(node->index);
    }

    memory_free(node);
}


static TrieNode* PURE
trienode_get_next(TrieNode* node, const TRIE_LETTER_TYPE letter) {

    unsigned i;
    Pair* next;

    ASSERT(node);
    next = (Pair*)node->next;

    if (LIKELY(node->index != NULL)) {
        // high-fanout node: O(1) open-addressing lookup
        const uint32_t capacity = trienode_index_capacity_for(node->n);
        uint32_t slot = trienode_index_start(
            trienode_letter_hash(letter), capacity);

        while (true) {
            const uint32_t entry = trienode_index_get(node->index, node->n, slot);
            if (entry == 0)
                return NULL;
            if (next[entry - 1].letter == letter)
                return next[entry - 1].child;
            slot += 1;
            if (slot == capacity)
                slot = 0;
        }
    }

    for (i=0; i < node->n; i++)
        if (next[i].letter == letter) {
            return next[i].child;
        }

    return NULL;
}


static TristateResult
trienode_unset_next_pointer(TrieNode* node, TrieNode* child) {

    unsigned i;
    unsigned index;
    Pair* next;

    ASSERT(node);
    for (i=0; i < node->n; i++) {
        if (node->next[i].child == child) {
            index = i;
            goto found;
        }
    }

    return FALSE;

found:
    if (node->n == 1) {
        // there is just one node
        node->n = 0;
        memory_free(node->next);
        node->next = NULL;
        if (node->index) {
            memory_free(node->index);
            node->index = NULL;
        }
        return TRUE;
    }

    // there are more nodes, reallocation is needed

    next = (Pair*)memory_alloc((node->n - 1) * sizeof(Pair));
    if (UNLIKELY(next == NULL)) {
        return MEMORY_ERROR;
    }

    for (i=0; i < index; i++) {
        next[i] = node->next[i];
    }

    for (i=index + 1; i < node->n; i++) {
        next[i - 1] = node->next[i];
    }

    memory_free(node->next);
    node->next = next;
    node->n -= 1;

    // positions in the array shifted, so the hash index has to be rebuilt
    // (or dropped when the node became small); on allocation failure we
    // simply drop it, and lookups fall back to a linear scan
    if (node->index) {
        void* new_index = trienode_index_create(node->next, node->n);
        memory_free(node->index);
        node->index = new_index;
    }

    return TRUE;
}


static TrieNode* PURE
trienode_get_ith_unsafe(TrieNode* node, size_t index) {
    ASSERT(node);

    return node->next[index].child;
}


static TRIE_LETTER_TYPE PURE
trieletter_get_ith_unsafe(TrieNode* node, size_t index) {
    ASSERT(node);

    return node->next[index].letter;
}


static TrieNode*
trienode_set_next(TrieNode* node, const TRIE_LETTER_TYPE letter, TrieNode* child) {

    int n;
    void* next;

    ASSERT(node);
    ASSERT(child);
    ASSERT(trienode_get_next(node, letter) == NULL);

    n = node->n;
    next = (TrieNode**)memory_realloc(node->next, (n + 1) * (sizeof(Pair)));
    if (next) {

        node->next = next;
        node->next[n].letter = letter;
        node->next[n].child = child;
        node->n += 1;

        /*
            Maintain the hash index. Growing one entry at a time would make
            constructing a wide node quadratic, so while the node is small
            the index is rebuilt only when it crosses the threshold; once
            it has an index, appends are inserted in place until the table
            fills up, and then the index is rebuilt at the next capacity.

            If any allocation here fails we fall back to a linear scan;
            correctness is unaffected.
        */
        if (node->index) {
            const uint32_t capacity = trienode_index_capacity_for(node->n);

            // The index is valid for exactly one (n -> capacity, entry width)
            // mapping. Rebuild it only when the new child count changes that
            // mapping; otherwise insert the new child in place. Comparing
            // sizes rather than just capacities also covers the transition
            // from 16- to 32-bit entries.
            if (capacity == 0) {
                // node outgrew what a 32-bit slot table can address; fall
                // back to the linear scan
                memory_free(node->index);
                node->index = NULL;
            }
            else if (trienode_index_size(node->n) != trienode_index_size(node->n - 1)) {
                void* new_index = trienode_index_create(node->next, node->n);
                memory_free(node->index);
                node->index = new_index;
            } else {
                trienode_index_insert(node->index, capacity, node->n,
                                      node->next, node->n - 1);
            }
        }
        else if (node->n >= TRIENODE_HASH_THRESHOLD) {
            node->index = trienode_index_create(node->next, node->n);
        }

        return child;
    }
    else
        return NULL;
}


#ifdef DEBUG_LAYOUT
void trienode_dump_layout() {
#define field_size(TYPE, name) sizeof(((TYPE*)NULL)->name)
#define field_ofs(TYPE, name) offsetof(TYPE, name)
#define field_dump(TYPE, name) printf("- %-12s: %d %d\n", #name, field_size(TYPE, name), field_ofs(TYPE, name));

    printf("TrieNode (size=%lu):\n", sizeof(TrieNode));
    field_dump(TrieNode, output);
    field_dump(TrieNode, fail);
    field_dump(TrieNode, n);
    field_dump(TrieNode, eow);
    field_dump(TrieNode, next);
    field_dump(TrieNode, index);

    printf("Pair (size=%lu):\n", sizeof(Pair));
    field_dump(Pair, letter);
    field_dump(Pair, child);

#undef field_dump
#undef field_size
#undef field_ofs
}
#endif


UNUSED static void
trienode_dump_to_file(TrieNode* node, FILE* f) {
    unsigned i;

    ASSERT(node != NULL);
    ASSERT(f != NULL);

    if (node->n == 0)
        fprintf(f, "leaf ");

    fprintf(f, "node %p\n", node);
    if (node->eow)
        fprintf(f, "- eow [%p]\n", node->output.object);

    fprintf(f, "- fail: %p\n", node->fail);
    if (node->n > 0) {
        if (node->next == NULL) {
            fprintf(f, "- %d next: %p\n", node->n, node->next);
        } else {
            fprintf(f, "- %d next: [(%d; %p)", node->n, node->next[0].letter, node->next[0].child);
            for (i=1; i < node->n; i++)
                fprintf(f, ", (%d; %p)", node->next[i].letter, node->next[i].child);
            fprintf(f, "]\n");
        }
    }
}

