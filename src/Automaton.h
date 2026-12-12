/*
    This is part of pyahocorasick Python module.

    Automaton class methods

    Author    : Wojciech Muła, wojciech_mula@poczta.onet.pl
    WWW       : http://0x80.pl
    License   : BSD-3-Clause (see LICENSE)
*/
#ifndef ahocorasick_Automaton_h_included
#define ahocorasick_Automaton_h_included

#include "common.h"
#include "trie.h"

typedef enum {
    EMPTY       = 0,
    TRIE        = 1,
    AHOCORASICK = 2
} AutomatonKind;


static bool
check_kind(const int kind);


typedef enum {
    STORE_INTS   = 10,
    STORE_LENGTH = 20,
    STORE_ANY    = 30
} KeysStore;


static bool
check_store(const int store);


typedef enum {
    KEY_STRING   = 100,
    KEY_SEQUENCE = 200
} KeyType;


static bool
check_key_type(const int key_type);


struct Input {
    Py_ssize_t          wordlen;
    TRIE_LETTER_TYPE*   word;
    PyObject*           py_word;
    bool is_copy;
#ifdef PEP393_UNICODE
    /* Zero-copy view into a PEP 393 unicode object.  When data != NULL the
       letters are read directly from the object's native (1, 2 or 4 byte)
       buffer, so no UCS-4 copy of the input is made. */
    const void*         data;
    int                 kind;
#endif
};

/* Read a single letter from an input.  Uses the zero-copy view when one is
   available (see prepare_input) and falls back to the UCS-4 buffer. */
static inline ALWAYS_INLINE TRIE_LETTER_TYPE
input_get_letter(const struct Input* input, Py_ssize_t index) {
#ifdef PEP393_UNICODE
    if (input->data != NULL)
        return (TRIE_LETTER_TYPE)PyUnicode_READ(input->kind, input->data, index);
#endif
    return input->word[index];
}


/* Direct lookup of the root's children by the first letter.  Scans spend
   nearly all their time at the root when no key prefix matches, so the
   linear child scan is the dominant cost there.  The table is indexed by
   the letter itself and sized to the largest root child's letter, keeping
   it tiny for ordinary text patterns; for large alphabets it is simply not
   built and the regular linear scan is used. */
typedef struct RootIndex {
    TrieNode**  children;   ///< indexed by letter, NULL when absent
    size_t      size;       ///< number of entries, 0 when no table
    TrieNode*   root;       ///< automaton root, for the fallback scan
} RootIndex;

static bool
root_index_build(RootIndex* index, TrieNode* root, KeyType key_type);

static void
root_index_free(RootIndex* index);

/* returns the root's child for a letter, or NULL */
static inline ALWAYS_INLINE TrieNode*
root_index_get(const RootIndex* index, const TRIE_LETTER_TYPE letter) {

    if (index->children == NULL)
        return trienode_get_next(index->root, letter);

    if (LIKELY((size_t)letter < index->size))
        return index->children[letter];

    return NULL;
}


typedef struct AutomatonStatistics {
    int         version;

    Py_ssize_t     nodes_count;        ///< total number of nodes
    Py_ssize_t     words_count;        ///< len(automaton)
    Py_ssize_t     longest_word;       ///< longest word
    Py_ssize_t     links_count;        ///< links count
    Py_ssize_t     sizeof_node;        ///< size of single node (a C structure)
    Py_ssize_t     total_size;         ///< total size in bytes
} AutomatonStatistics;


typedef struct Automaton {
    PyObject_HEAD

    AutomatonKind   kind;   ///< current kind of automaton
    KeysStore       store;  ///< type of values: copy of string, bare integer, python  object
    KeyType         key_type;    ///< type of keys: strings or integer sequences
    int             count;  ///< number of distinct words
    int             longest_word;   ///< length of the longest word
    TrieNode*       root;   ///< root of a trie

    int             version;    ///< current version of automaton, incremented by add_word, clean and make_automaton; used to lazy invalidate iterators

    AutomatonStatistics stats;  ///< statistics
} Automaton;

/*------------------------------------------------------------------------*/

static bool
automaton_unpickle(
    Automaton* automaton,
    PyObject* bytes_list,
    PyObject* values
);

static PyObject*
automaton_create(void);

/* __init__ */
static PyObject*
automaton_new(PyTypeObject* self, PyObject* args, PyObject* kwargs);

/* clear() */
static PyObject*
automaton_clear(PyObject* self, PyObject* args);

/* len() */
static Py_ssize_t
automaton_len(PyObject* self);

/* add_word */
static PyObject*
automaton_add_word(PyObject* self, PyObject* args);

/* clear() */
static PyObject*
automaton_clear(PyObject* self, PyObject* args);

/* __contains__ */
static int
automaton_contains(PyObject* self, PyObject* args);

/* exists() */
static PyObject*
automaton_exists(PyObject* self, PyObject* args);

/* match() */
static PyObject*
automaton_match(PyObject* self, PyObject* args);

/* get() */
static PyObject*
automaton_get(PyObject* self, PyObject* args);

/* make_automaton() */
static PyObject*
automaton_make_automaton(PyObject* self, PyObject* args);

/* find_all() */
static PyObject*
automaton_find_all(PyObject* self, PyObject* args);

/* keys() */
static PyObject*
automaton_keys(PyObject* self, PyObject* args);

/* values() */
static PyObject*
automaton_values(PyObject* self, PyObject* args);

/* items() */
static PyObject*
automaton_items(PyObject* self, PyObject* args);

/* iter() */
static PyObject*
automaton_iter(PyObject* self, PyObject* args, PyObject* keywds);

/* iter_long() */
static PyObject*
automaton_iter_long(PyObject* self, PyObject* args);

/* get_stats() */
static PyObject*
automaton_get_stats(PyObject* self, PyObject* args);

#endif
