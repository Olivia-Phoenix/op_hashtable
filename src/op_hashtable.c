#include "op_hashtable.h"
#include "op_hashtable_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <stdio.h>

#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#if defined(__linux__) || defined(__FreeBSD__) || defined(__DragonFly__) || \
    defined(__OpenBSD__) || defined(__NetBSD__)
#include <sys/random.h>
#define OP_HAVE_GETRANDOM 1
#endif
#endif

/* MSVC's C library headers do not define max_align_t; long double has the
   strictest alignment among the standard C types on MSVC targets. */
#if defined(_MSC_VER) && !defined(__clang__)
#define OP_MAX_ALIGN _Alignof(long double)
#else
#define OP_MAX_ALIGN _Alignof(max_align_t)
#endif

_Static_assert(sizeof(op_hasht_base) <= 64, "base must stay in one cache line");
_Static_assert(offsetof(op_hasht_base, entries) + sizeof(op_hasht_node *) <= 32,
               "hot bucket fields must stay in the first 32 bytes");

static inline size_t op_bucket_index(const op_hasht_base *ht, uint64_t keyhash) {
  return (size_t)(keyhash & ht->entries_mask);
}

/* Link every unused overflow slot into the collision-table free list. Free
   slots are chained through their next pointer; their key is NULL. */
static void op_extfree_init(op_hasht_base *ht) {
  ht->extfree = NULL;
  for (size_t i = ht->maxentries; i < ht->maxentries + ht->maxextended; i++) {
    op_hasht_node *slot = &ht->entries[i];
    slot->next = ht->extfree;
    ht->extfree = slot;
  }
}

static void op_extfree_push(op_hasht_base *ht, op_hasht_node *slot) {
  slot->key = NULL;
  slot->next = ht->extfree;
  ht->extfree = slot;
}

#if !defined(_WIN32)
static int op_read_dev_urandom(uint64_t *out) {
  unsigned char *buf = (unsigned char *)out;
  size_t filled = 0;
  int fd = open("/dev/urandom", O_RDONLY);
  if (fd < 0) return -1;
  while (filled < sizeof *out) {
    ssize_t got = read(fd, buf + filled, sizeof *out - filled);
    if (got < 0) {
      if (errno == EINTR) continue;
      close(fd);
      return -1;
    }
    if (got == 0) {
      close(fd);
      return -1;
    }
    filled += (size_t)got;
  }
  close(fd);
  return 0;
}
#endif

static uint64_t op_random_seed(void) {
  uint64_t seed = 0;
#if defined(_WIN32)
  if (BCryptGenRandom(NULL, (PUCHAR)&seed, (ULONG)sizeof seed,
                      BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
    return 0;
  }
#else
#if defined(OP_HAVE_GETRANDOM)
  {
    unsigned char *buf = (unsigned char *)&seed;
    size_t filled = 0;
    int ok = 1;
    while (filled < sizeof seed) {
      ssize_t got = getrandom(buf + filled, sizeof seed - filled, 0);
      if (got < 0) {
        if (errno == EINTR) continue;
        ok = 0;
        break;
      }
      if (got == 0) {
        ok = 0;
        break;
      }
      filled += (size_t)got;
    }
    if (!ok && op_read_dev_urandom(&seed) != 0) return 0;
  }
#else
  if (op_read_dev_urandom(&seed) != 0) return 0;
#endif
#endif
  return seed;
}

/* Length scan for the `_s` entry points. Unrolled four bytes at a time, with
   each byte only read after the previous bytes proved non-NUL, so it never
   reads past the terminator. Kept as a loop rather than a libc strlen call:
   call overhead and callee-saved spills around strlen cost more than the
   scan itself for short keys. */
static inline size_t op_strlen_bytes(const unsigned char *s) {
  const unsigned char *p = s;
  for (;;) {
    if (p[0] == 0) return (size_t)(p - s);
    if (p[1] == 0) return (size_t)(p + 1 - s);
    if (p[2] == 0) return (size_t)(p + 2 - s);
    if (p[3] == 0) return (size_t)(p + 3 - s);
    p += 4;
  }
}

static inline uint64_t op_rotl64(uint64_t x, unsigned int r) {
  return (x << r) | (x >> (64u - r));
}

static inline uint64_t op_load64(const unsigned char *p) {
  uint64_t v;
  memcpy(&v, p, sizeof v);
  return v;
}

static inline uint32_t op_load32(const unsigned char *p) {
  uint32_t v;
  memcpy(&v, p, sizeof v);
  return v;
}

/* Seeded word-at-a-time hash. Handles eight bytes per iteration, four bytes
   next, then a small tail; a final avalanche spreads the result into the low
   bits used by the power-of-two bucket mask. Identical bytes and length give
   identical hashes regardless of the caller's API family, and the per-table
   seed makes bucket placement unpredictable to remote input. */
uint64_t op_hashtable_internal_hash(const unsigned char *key, size_t keylen,
                                    uint64_t seed) {
  const uint64_t p1 = 0x9E3779B185EBCA87ULL;
  const uint64_t p2 = 0xC2B2AE3D27D4EB4FULL;
  const uint64_t p3 = 0x165667B19E3779F9ULL;
  uint64_t h = seed ^ ((uint64_t)keylen * p1);
  const unsigned char *p = key;
  size_t len = keylen;

  while (len >= 8) {
    uint64_t k = op_load64(p) * p2;
    h ^= k;
    h = op_rotl64(h, 27) * p1 + p3;
    p += 8;
    len -= 8;
  }
  if (len >= 4) {
    h ^= (uint64_t)op_load32(p) * p1;
    h = op_rotl64(h, 23) * p2;
    p += 4;
    len -= 4;
  }
  if (len > 0) {
    uint64_t tail = 0;
    if (len == 3) {
      tail = ((uint64_t)p[2] << 16) | ((uint64_t)p[1] << 8) | (uint64_t)p[0];
    } else if (len == 2) {
      tail = ((uint64_t)p[1] << 8) | (uint64_t)p[0];
    } else {
      tail = (uint64_t)p[0];
    }
    h ^= tail * p3;
    h = op_rotl64(h, 11) * p1;
  }

  h ^= h >> 33;
  h *= p2;
  h ^= h >> 29;
  h *= p3;
  h ^= h >> 32;
  return h;
}

uint64_t op_hashtable_internal_fnv1a(const unsigned char *input_str, size_t length) {
	uint64_t crc = op_hash_offset_basis;
	
	for (uint64_t offset = 0; offset < length; offset++) {
		crc = crc ^ (uint64_t)input_str[offset];
		crc = crc * op_hash_fnv_prime;
	}
	return crc;
}

uint64_t op_hashtable_internal_fnv1a_s(const unsigned char *input_str, size_t *length) {
	uint64_t crc = op_hash_offset_basis;
	uint64_t offset;
	
	for (offset = 0; input_str[offset] != 0; offset++) {
		crc = crc ^ (uint64_t)input_str[offset];
		crc = crc * op_hash_fnv_prime;
	}
	/* Hash the terminating NUL too (XOR with 0 is a no-op), so the result
	   matches fnv1a(input_str, strlen(input_str) + 1). */
	crc = crc * op_hash_fnv_prime;
	*length = offset+1;
	return crc;
}

void *op_hashtable_create(void) {
  op_hasht_base *htbase;
  htbase = (op_hasht_base *) calloc(1,sizeof(op_hasht_base));
  if (htbase == NULL) {
    return NULL;
  }

  htbase->maxentries = 16; //Number of hash buckets
  htbase->entries_mask = 0x0f; //Used for fast pseudo modulo
  htbase->maxextended = 4; //Number of collision table entries

  size_t allocsize = htbase->maxentries+htbase->maxextended;
  op_hasht_node* nodetable;
  nodetable = (op_hasht_node *) calloc(allocsize,sizeof(op_hasht_node));
  if (!nodetable) {
    free(htbase);
    return NULL;
  }
  htbase->entries = nodetable;
  op_extfree_init(htbase);

  uint64_t seed = op_random_seed();
  if (seed == 0) {
    free(nodetable);
    free(htbase);
    return NULL;
  }
  htbase->seed = seed;

  return (void *) htbase;
}

void op_hashtable_destroy(void *htable) {
  if (htable == NULL) return;
  op_hasht_base *htbase = (op_hasht_base *) htable;
  for (size_t i=0; i<(htbase->maxentries+htbase->maxextended); i++) {
    if (htbase->entries[i].key != NULL) {
      free(htbase->entries[i].key);
    }
  }
  free(htbase->entries);
  free(htbase);
}

void op_hashtable_internal_diag_dump(void *htable) {
  if (htable == NULL) return;
  op_hasht_base *htbase = (op_hasht_base *)htable;
  printf("numentries: %zu\n", htbase->numentries);
  printf("maxentries: %zu\n", htbase->maxentries);
  printf("numextended: %zu\n", htbase->numextended);
  printf("maxextended: %zu\n", htbase->maxextended);
  printf("entries_mask: 0x%zx\n", htbase->entries_mask);
}

size_t op_hashtable_entry_count(void *htable) {
  if (htable == NULL) return 0;
  op_hasht_base *htbase = (op_hasht_base *)htable;
  return htbase->numentries;
}

int op_hashtable_add_s(void *hashtable, const void *key, const void *value, size_t valuelen) {
  if (hashtable == NULL || key == NULL) return -1;
  if (value == NULL && valuelen > 0) return -1;
  op_hasht_base* htbase = (op_hasht_base *) hashtable;
  const unsigned char *uckey = (const unsigned char *) key;
  const unsigned char *ucvalue = (const unsigned char *) value;
  size_t keylen = op_strlen_bytes(uckey) + 1;
  uint64_t keyhash = op_hashtable_internal_hash(uckey, keylen, htbase->seed);

  return op_hashtable_add_internal(htbase, uckey, keylen, ucvalue, valuelen, keyhash);
}

int op_hashtable_add_b(void *htable, const void *key, size_t keylen, const void *value,
   size_t valuelen) {
  if (htable == NULL || key == NULL) return -1;
  if (value == NULL && valuelen > 0) return -1;

  const unsigned char *uckey = (const unsigned char *) key;
  const unsigned char *ucvalue = (const unsigned char *) value;
  op_hasht_base* htbase = (op_hasht_base *) htable;
  uint64_t keyhash = op_hashtable_internal_hash(uckey, keylen, htbase->seed);

  return op_hashtable_add_internal(htbase, uckey, keylen, ucvalue, valuelen, keyhash);
}


int op_hashtable_add_internal(op_hasht_base* htbase, const unsigned char* key,
   size_t keylen, const unsigned char* value, size_t valuelen, uint64_t keyhash) {

  if (htbase == NULL) return -1;
  if (key == NULL && keylen > 0) return -1;
  if (value == NULL && valuelen > 0) return -1;
  if (keylen > SIZE_MAX - valuelen) return -1;

  /* Store the value at a boundary suitable for any C type. Round the key
     length up, leaving keylen and vallen as the caller supplied them. */
  const size_t alignment = OP_MAX_ALIGN;
  const size_t padding = (alignment - (keylen % alignment)) % alignment;
  if (padding > SIZE_MAX - keylen) return -1;
  const size_t value_offset = keylen + padding;
  if (value_offset > SIZE_MAX - valuelen) return -1;

  unsigned char *kvblock = malloc(value_offset+valuelen); //Allocate key and value
  if (kvblock==NULL) { //together in a single buffer
    return -1;
  }

  op_hasht_node *target = op_hashtable_internal_allocate_empty(htbase, keyhash, key, keylen);
  if (target == NULL) { //and allocate an entry. On collision, overwrite exact matches
    free(kvblock);
    return -1;
  }

  if (keylen > 0) memcpy(kvblock, key, keylen);
  if (valuelen > 0) memcpy(&kvblock[value_offset], value, valuelen);
  free(target->key); //Release the old block only once the replacement exists
  target->keylen = keylen;
  target->keyhash = keyhash;
  target->key = kvblock;
  target->vallen = valuelen;
  target->value = &kvblock[value_offset];
  // Leave target->next pointer alone, as it's set in the allocation function
  return 0;
}

op_hasht_node *op_hashtable_internal_allocate_empty(op_hasht_base *htbase, uint64_t keyhash,
    const unsigned char*key, size_t keylen) {

  size_t shorthash = op_bucket_index(htbase, keyhash);

  //Handle best case - there is a free entry in the table at the hash index
  op_hasht_node *candidate = &htbase->entries[shorthash];
  if (candidate->key==NULL) { //If entry is empty
    htbase->numentries++; //Increment number of filled entries
    candidate->next = NULL;
    return candidate; //and return
  }


  //Handle table collision - test for entry equality.
  //If equal - handle overwrite of value
  op_hasht_node *prev = NULL;
  while (candidate) { //this is a loop to follow the chain of next pointers
    if (op_hashtable_internal_check_eq(candidate, keyhash, key, keylen)) { //If equal
      return candidate; //and return this entry to be reused
    }
    prev = candidate; //Otherwise, stash the address - we may need it to
                      //add an entry to the end of the chain
    candidate = candidate->next; //follow the chain of next pointers. NULL
                                 //pointer indicates last entry in chain
  }

  //We need to add an entry to the collision table
  if (htbase->numextended == htbase->maxextended) { //Is there room?
    if (op_hashtable_internal_rehash(htbase) < 0) { //If not, rehash the table
      return NULL;
    }
    return op_hashtable_internal_allocate_empty(htbase, keyhash, key, keylen); //And try again
  }
  //Otherwise, take the next free slot from the collision-table free list
  if (htbase->extfree == NULL) {
    return NULL; //Should be unreachable while numextended < maxextended
  }
  candidate = htbase->extfree;
  htbase->extfree = candidate->next;
  candidate->next = NULL;
  prev->next = candidate;
  htbase->numentries++; //update the counters
  htbase->numextended++;
  return candidate; //and return that entry
}

/* Compare two keys of equal length in 8- and 4-byte chunks without a libc
   call. Early exits keep the loop scalar, so short-key comparisons do not
   pull in the NEON setup and callee-saved spills that a vectorized loop
   would need. */
static inline int op_key_equal(const unsigned char *a, const unsigned char *b,
                               size_t len) {
  while (len >= 8) {
    uint64_t x, y;
    memcpy(&x, a, sizeof x);
    memcpy(&y, b, sizeof y);
    if (x != y) return 0;
    a += 8;
    b += 8;
    len -= 8;
  }
  if (len >= 4) {
    uint32_t x, y;
    memcpy(&x, a, sizeof x);
    memcpy(&y, b, sizeof y);
    if (x != y) return 0;
    a += 4;
    b += 4;
    len -= 4;
  }
  while (len > 0) {
    if (*a != *b) return 0;
    a++;
    b++;
    len--;
  }
  return 1;
}

int op_hashtable_internal_check_eq(op_hasht_node *candidate, uint64_t keyhash,
    const unsigned char* key, size_t keylen) {
  if (candidate->keyhash != keyhash) { //Fastpath- eliminate the impossibles quickly
    return 0;
  }
  if (candidate->keylen != keylen) { //If it's not the same hash or length, it can't match
    return 0;
  }
  return op_key_equal(candidate->key, key, keylen);
}

int op_hashtable_internal_rehash(op_hasht_base *hasht) {
  op_hasht_node *target=NULL;
  op_hasht_base temp_base = {0};
  temp_base.maxentries = hasht->maxentries << 1; //Double the number of entries
  //Bit hack to add an extra 1 bit to the mask
  temp_base.entries_mask = (hasht->entries_mask << 1) | 0x01;
  temp_base.maxextended = hasht->maxextended << 1; //Double the collision table size
  temp_base.seed = hasht->seed;

  //Allocate a replacement entries table
  size_t alloc_size = (temp_base.maxentries+temp_base.maxextended);
  temp_base.entries = (op_hasht_node *)calloc(alloc_size,sizeof(op_hasht_node));
  if (!temp_base.entries) {
    return -1;
  }
  op_extfree_init(&temp_base);

  //Move the old entries over to the new entries list
  //Go through the entire array including the collisions table
  for (size_t i=0; i<(hasht->maxentries+hasht->maxextended);i++){
    if (hasht->entries[i].key == NULL) { //Skip empty entries
      continue;
    }
    target = op_hashtable_internal_allocate_empty(&temp_base, hasht->entries[i].keyhash,
      hasht->entries[i].key, hasht->entries[i].keylen); //Allocate new entry
    if (target == NULL) {
      free(temp_base.entries);
      return -1;
    }
    //Copy over the old entry into the newly allocated space
    target->keylen = hasht->entries[i].keylen;
    target->keyhash = hasht->entries[i].keyhash;
    target->key = hasht->entries[i].key;
    target->vallen = hasht->entries[i].vallen;
    target->value = hasht->entries[i].value;
    //Not copying next pointer as this is handled by the allocator
  }

  free(hasht->entries); //Free the memory of the old entries array

  //Copy the temp base over the old base
  hasht->numentries = temp_base.numentries;
  hasht->maxentries = temp_base.maxentries;
  hasht->numextended = temp_base.numextended;
  hasht->maxextended = temp_base.maxextended;
  hasht->entries_mask = temp_base.entries_mask;
  hasht->seed = temp_base.seed;
  hasht->entries = temp_base.entries;
  hasht->extfree = temp_base.extfree;

  return 0;
}

void *op_hashtable_get_key_s(void *hasht, const void *key, size_t *vallen) {
  if (hasht == NULL || key == NULL) return NULL;
  op_hasht_base *htbase = (op_hasht_base *)hasht;
  const unsigned char *uckey = (const unsigned char *) key;
  size_t keylen = op_strlen_bytes(uckey) + 1;
  uint64_t keyhash = op_hashtable_internal_hash(uckey, keylen, htbase->seed);
  return (void *)op_hashtable_get_key_internal(htbase, uckey, keylen, keyhash, vallen);
}

void *op_hashtable_get_key_b(void *hasht, const void *key,
   size_t keylen, size_t *vallen) {
  if (hasht == NULL || key == NULL) return NULL;
  op_hasht_base *htbase = (op_hasht_base *)hasht;
  const unsigned char *uckey = (const unsigned char *) key;
  uint64_t keyhash = op_hashtable_internal_hash(uckey, keylen, htbase->seed);
  return (void *)op_hashtable_get_key_internal(htbase, uckey, keylen, keyhash, vallen);
}

unsigned char *op_hashtable_get_key_internal(op_hasht_base *htbase, const unsigned char *key,
   size_t keylen, uint64_t keyhash, size_t *vallen) {
  op_hasht_node *candidate=&htbase->entries[op_bucket_index(htbase, keyhash)];
  if (candidate->key==NULL) {
    return NULL;
  }

  while (candidate) {
    if (op_hashtable_internal_check_eq(candidate, keyhash, key, keylen) == 1) {
      if (vallen != NULL) {
        *vallen = candidate->vallen;
      }
      return candidate->value;
    }
    candidate = candidate->next;
  }
  return NULL;
}

int op_hashtable_del_s(void *hashtable, const void *key) {
  if (hashtable == NULL || key == NULL) return -1;
  const unsigned char *uckey = (const unsigned char *) key;
  op_hasht_base *htbase = (op_hasht_base *)hashtable;
  size_t keylen = op_strlen_bytes(uckey) + 1;
  uint64_t keyhash = op_hashtable_internal_hash(uckey, keylen, htbase->seed);

  return op_hashtable_delete_entry_internal(htbase, uckey, keylen, keyhash);
}

int op_hashtable_del_b(void *hashtable, const void *key, size_t keylen) {
  if (hashtable == NULL || key == NULL) return -1;
  const unsigned char *uckey = (const unsigned char *) key;
  op_hasht_base *htbase = (op_hasht_base *)hashtable;
  uint64_t keyhash = op_hashtable_internal_hash(uckey, keylen, htbase->seed);

  return op_hashtable_delete_entry_internal(htbase, uckey, keylen, keyhash);
}

int op_hashtable_delete_entry_internal(op_hasht_base *htbase, const unsigned char *key,
   size_t keylen, uint64_t keyhash) {
  op_hasht_node *candidate = &htbase->entries[op_bucket_index(htbase, keyhash)];
  if (candidate->key==NULL) {
    return -1; //Key not found
  }

  op_hasht_node *prev = NULL;
  
  while (candidate != NULL) {
    if (op_hashtable_internal_check_eq(candidate, keyhash, key, keylen) == 1) {
      break;
    }
    prev = candidate;
    candidate = candidate->next;
  }
  
  if (candidate==NULL) {
    return -1; //Key not found
  }

  //free candidate key and value buffers
  free(candidate->key);

  //zero hash table entry
  candidate->key = NULL;

  //decrement entry count
  htbase->numentries--;

  if ((prev == NULL) && (candidate->next == NULL)) {
    return 0; //Fastpath - no special case code
  }

  //decrement collision buffer count
  htbase->numextended--;

  //If we're in a overflow bucket and there's no one chained after us
  if ((prev != NULL) && (candidate->next == NULL)) {
    prev->next = NULL; //Just nuke the pointer to us
    op_extfree_push(htbase, candidate); //and recycle the collision slot
    return 0; //and exit
  }

  //If we're in an overflow bucket in the middle of a chain
  if ((prev != NULL) && (candidate->next != NULL)) {
    prev->next = candidate->next; //Snap the pointer, cutting us out
    op_extfree_push(htbase, candidate); //and recycle the collision slot
    return 0; //and exit
  }

  //If we're in a primary bucket, but there's a bucket chained after us
  if ((prev == NULL) && (candidate->next != NULL)) {
    //move the collision buffer entry into the main bucket
    op_hasht_node *next=candidate->next; //Save a copy of the pointer to the
                                      //bucket we're copying
    *candidate=*next; //Copy over ourself

    //recycle the now-empty collision slot
    op_extfree_push(htbase, next);
    return 0; //and return
  }
  return -2; //Can't happen
}

int op_hashtable_foreachkey(void *hashtable, void *passthrough, int(*calleach)(void *, void *, size_t)) {
	if (hashtable == NULL) return -1;
	op_hasht_base *htbase = (op_hasht_base*)hashtable;
	op_hasht_node *htnodes = htbase->entries;
	int rv;
	size_t entrycount = htbase->maxentries+htbase->maxextended;
	for (size_t offset=0; offset < entrycount; offset++) {
		if (htnodes[offset].key != NULL) {
			rv = calleach(passthrough, (void *)htnodes[offset].key, htnodes[offset].keylen);
			if (rv) {
				return rv;
			}
		}
	}
	return 0;
}


int op_hashtable_foreachpair(void *hashtable, void *passthrough, int(*calleach)(void *, void *, size_t, void *, size_t)) {
	if (hashtable == NULL) return -1;
	op_hasht_base *htbase = (op_hasht_base*)hashtable;
	op_hasht_node *htnodes = htbase->entries;
	int rv;
	size_t entrycount = htbase->maxentries+htbase->maxextended;
	for (size_t offset=0; offset < entrycount; offset++) {
		if (htnodes[offset].key != NULL) {
			rv = calleach(passthrough, (void *)htnodes[offset].key, htnodes[offset].keylen, (void *)htnodes[offset].value, htnodes[offset].vallen);
			if (rv) {
				return rv;
			}
		}
	}
	return 0;
}

