#ifndef __HASHTABLE_H
#define __HASHTABLE_H true

#include <stdint.h>
#include <stddef.h>

typedef struct HASHT_NODE {
  size_t keylen;
  uint64_t keyhash;
  unsigned char* key;
  size_t vallen;
  unsigned char* value;
  struct HASHT_NODE *next;
} hasht_node;

typedef struct HASHT_BASE {
  size_t numentries;
  size_t entries_mask;
  size_t maxentries;
  size_t numextended;
  size_t maxextended;
  hasht_node *entries;
} hasht_base;

uint64_t crc_64_ecma(const unsigned char *input_str, size_t length);
uint64_t crc_64_ecma_s(const unsigned char *input_str, size_t *length);
void *hashtable_new(void);
int hashtable_destroy(void *htable);
void hashtable_diag_dump(void *htable);
size_t hashtable_entry_count(void *htable);
int hashtable_add_s(void *hashtable, void* key, void* value, size_t valuelen);
int hashtable_add_b(void *htable, void* key, size_t keylen, void* value,
   size_t valuelen);
int hashtable_add_internal(hasht_base* htbase, const unsigned char* key,
   size_t keylen, const unsigned char* value, size_t valuelen, uint64_t keyhash);
hasht_node *hashtable_allocate_empty(hasht_base *htbase, uint64_t keyhash,
   const unsigned char*key, size_t keylen);
int hashtable_check_eq(hasht_node *candidate, uint64_t keyhash,
   const unsigned char* key, size_t keylen);
int hashtable_rehash(hasht_base *hasht);
void *hashtable_get_key_s(void *hasht, void *key, size_t *vallen);
void *hashtable_get_key_b(void *hasht, void *key,
   size_t keylen, size_t *vallen);
unsigned char *hashtable_get_key_internal(hasht_base *htbase, const unsigned char *key,
  size_t keylen, uint64_t keyhash, size_t *vallen);
int hashtable_del_b(void *hashtable, void *key, size_t keylen);
int hashtable_del_s(void *hashtable, void *key);
int hashtable_delete_entry_internal(hasht_base *htbase, const unsigned char *key,
   size_t keylen, uint64_t keyhash);
int hashtable_foreachkey(void *hashtable, void *passthrough, int(*calleach)(void *, void *, size_t));
int hashtable_foreachpair(void *hashtable, void *passthrough, int(*calleach)(void *, void *, size_t, void *, size_t));
#endif
