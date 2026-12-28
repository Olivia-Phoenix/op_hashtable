#ifndef OP_HASHTABLE_INTERNAL_H
#define OP_HASHTABLE_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#include "op_hashtable.h"

typedef struct OP_HASHTABLE_NODE {
  size_t keylen;
  uint64_t keyhash;
  unsigned char *key;
  size_t vallen;
  unsigned char *value;
  struct OP_HASHTABLE_NODE *next;
} op_hasht_node;

typedef struct OP_HASHTABLE_BASE {
  size_t entries_mask;
  uint64_t seed;
  op_hasht_node *entries;
  size_t numentries;
  size_t maxentries;
  size_t numextended;
  size_t maxextended;
  op_hasht_node *extfree;
} op_hasht_base;

#define op_hash_offset_basis 0xcbf29ce484222325ull
#define op_hash_fnv_prime 0x00000100000001b3ull

static inline uint64_t op_hashtable_internal_mix64(uint64_t keyhash, uint64_t seed) {
  uint64_t x = keyhash ^ seed;
  x ^= x >> 33;
  x *= 0xff51afd7ed558ccdULL;
  x ^= x >> 33;
  x *= 0xc4ceb9fe1a85ec53ULL;
  x ^= x >> 33;
  return x;
}

/* Internal functions. These functions are unstable and are not part of the
   public interface; do not use them outside this library and its tests. */

/* Seeded word-at-a-time key hash used for bucket placement. The result is
   already mixed with the table seed; a bucket is hash & entries_mask. */
uint64_t op_hashtable_internal_hash(const unsigned char *key, size_t keylen,
                                    uint64_t seed);

/* Legacy FNV-1a helpers and the MurmurHash3 finalizer, kept for the
   white-box tests. The table itself no longer uses them. */
uint64_t op_hashtable_internal_fnv1a(const unsigned char *input_str, size_t length);
uint64_t op_hashtable_internal_fnv1a_s(const unsigned char *input_str, size_t *length);
void op_hashtable_internal_diag_dump(void *htable);
int op_hashtable_add_internal(op_hasht_base *htbase, const unsigned char *key,
    size_t keylen, const unsigned char *value, size_t valuelen, uint64_t keyhash);
op_hasht_node *op_hashtable_internal_allocate_empty(op_hasht_base *htbase, uint64_t keyhash,
    const unsigned char *key, size_t keylen);
int op_hashtable_internal_check_eq(op_hasht_node *candidate, uint64_t keyhash,
    const unsigned char *key, size_t keylen);
int op_hashtable_internal_rehash(op_hasht_base *hasht);
unsigned char *op_hashtable_get_key_internal(op_hasht_base *htbase, const unsigned char *key,
    size_t keylen, uint64_t keyhash, size_t *vallen);
int op_hashtable_delete_entry_internal(op_hasht_base *htbase, const unsigned char *key,
    size_t keylen, uint64_t keyhash);

#endif /* OP_HASHTABLE_INTERNAL_H */
