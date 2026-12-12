#pragma once

#include "../trienode.h"

// We save all TrieNode's fields up to (excluding) `next`, because the array
// of pairs is stored just after the node. `index` is a runtime-only hash
// index and is never serialized; using offsetof keeps the on-disk record
// layout unchanged even though the struct grew.
#define PICKLE_TRIENODE_SIZE (offsetof(TrieNode, next))
#define PICKLE_SIZE_T_SIZE (sizeof(size_t))
#define PICKLE_CHUNK_COUNTER_SIZE (sizeof(Py_ssize_t))
