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
_Static_assert(offsetof(op_hasht_base, slots) + sizeof(op_hasht_slot *) <= 32,
               "hot bucket fields must stay in the first 32 bytes");
_Static_assert(sizeof(op_hasht_slot) == 16, "a slot must stay 16 bytes");

/* Every entry owns one malloc block: [keylen][vallen][key bytes][pad][value].
   The header keeps both lengths exact; the value is placed at the first
   max_align offset at or after the end of the key bytes. */
typedef struct OP_KV_HEADER {
  size_t keylen;
  size_t vallen;
} op_kv_header;

static inline size_t op_key_offset(void) {
  return sizeof(op_kv_header);
}

static inline size_t op_value_offset(size_t keylen) {
  const size_t alignment = OP_MAX_ALIGN;
  const size_t raw = sizeof(op_kv_header) + keylen;
  return ((raw + alignment - 1) / alignment) * alignment;
}

static inline op_kv_header *op_block_header(unsigned char *block) {
  return (op_kv_header *)(void *)block;
}

static inline const op_kv_header *op_block_header_const(const unsigned char *block) {
  return (const op_kv_header *)(const void *)block;
}

static inline unsigned char *op_block_key(unsigned char *block) {
  return block + op_key_offset();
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
   seed makes bucket placement unpredictable to remote input. Zero is remapped
   to one so it can never equal the empty-slot marker. */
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
  return h == 0 ? 1 : h;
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
  *length = offset + 1;
  return crc;
}

/* ---- open-addressing table internals ---- */

/* Compare a slot's stored key against a lookup key. The stored key length is
   read from the slot's block header. */
static inline int op_slot_matches(const op_hasht_slot *slot,
                                  const unsigned char *key, size_t keylen) {
  const op_kv_header *hdr = op_block_header_const(slot->block);
  if (hdr->keylen != keylen) return 0;
  return op_key_equal(op_block_key(slot->block), key, keylen);
}

/* Return the slot for an existing key, or NULL if the key is absent. */
static inline op_hasht_slot *op_slot_find(const op_hasht_base *ht, uint64_t hash,
                                          const unsigned char *key,
                                          size_t keylen) {
  size_t mask = ht->entries_mask;
  size_t i = (size_t)hash & mask;
  for (;;) {
    op_hasht_slot *slot = &ht->slots[i];
    if (slot->hash == 0) return NULL;
    if (slot->hash == hash && op_slot_matches(slot, key, keylen)) return slot;
    i = (i + 1) & mask;
  }
}

/* Double the slot table and reinsert the existing slots. Key/value blocks are
   not moved, so pointers returned before a rehash remain valid. */
static int op_hashtable_internal_grow(op_hasht_base *ht) {
  if (ht->capacity > SIZE_MAX / 2) return -1;
  size_t new_capacity = ht->capacity * 2;
  if (new_capacity > SIZE_MAX / sizeof(op_hasht_slot)) return -1;
  op_hasht_slot *newslots = (op_hasht_slot *)calloc(new_capacity, sizeof *newslots);
  if (newslots == NULL) return -1;

  size_t new_mask = new_capacity - 1;
  for (size_t i = 0; i < ht->capacity; i++) {
    op_hasht_slot s = ht->slots[i];
    if (s.hash == 0) continue;
    size_t j = (size_t)s.hash & new_mask;
    while (newslots[j].hash != 0) {
      j = (j + 1) & new_mask;
    }
    newslots[j] = s;
  }

  free(ht->slots);
  ht->slots = newslots;
  ht->capacity = new_capacity;
  ht->entries_mask = new_mask;
  return 0;
}

int op_hashtable_internal_rehash(op_hasht_base *hasht) {
  if (hasht == NULL) return -1;
  return op_hashtable_internal_grow(hasht);
}

void *op_hashtable_create(void) {
  op_hasht_base *htbase = (op_hasht_base *)calloc(1, sizeof(op_hasht_base));
  if (htbase == NULL) {
    return NULL;
  }

  htbase->capacity = 16;
  htbase->entries_mask = 15;

  op_hasht_slot *slots = (op_hasht_slot *)calloc(htbase->capacity, sizeof *slots);
  if (slots == NULL) {
    free(htbase);
    return NULL;
  }
  htbase->slots = slots;

  uint64_t seed = op_random_seed();
  if (seed == 0) {
    free(slots);
    free(htbase);
    return NULL;
  }
  htbase->seed = seed;

  return (void *)htbase;
}

void op_hashtable_destroy(void *htable) {
  if (htable == NULL) return;
  op_hasht_base *htbase = (op_hasht_base *)htable;
  for (size_t i = 0; i < htbase->capacity; i++) {
    if (htbase->slots[i].hash != 0) {
      free(htbase->slots[i].block);
    }
  }
  free(htbase->slots);
  free(htbase);
}

void op_hashtable_internal_diag_dump(void *htable) {
  if (htable == NULL) return;
  op_hasht_base *htbase = (op_hasht_base *)htable;
  printf("numentries: %zu\n", htbase->numentries);
  printf("capacity: %zu\n", htbase->capacity);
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
  op_hasht_base *htbase = (op_hasht_base *)hashtable;
  const unsigned char *uckey = (const unsigned char *)key;
  const unsigned char *ucvalue = (const unsigned char *)value;
  size_t keylen = op_strlen_bytes(uckey) + 1;
  uint64_t keyhash = op_hashtable_internal_hash(uckey, keylen, htbase->seed);

  return op_hashtable_add_internal(htbase, uckey, keylen, ucvalue, valuelen, keyhash);
}

int op_hashtable_add_b(void *htable, const void *key, size_t keylen, const void *value,
   size_t valuelen) {
  if (htable == NULL || key == NULL) return -1;
  if (value == NULL && valuelen > 0) return -1;

  const unsigned char *uckey = (const unsigned char *)key;
  const unsigned char *ucvalue = (const unsigned char *)value;
  op_hasht_base *htbase = (op_hasht_base *)htable;
  uint64_t keyhash = op_hashtable_internal_hash(uckey, keylen, htbase->seed);

  return op_hashtable_add_internal(htbase, uckey, keylen, ucvalue, valuelen, keyhash);
}

int op_hashtable_add_internal(op_hasht_base *htbase, const unsigned char *key,
   size_t keylen, const unsigned char *value, size_t valuelen, uint64_t keyhash) {

  if (htbase == NULL) return -1;
  if (key == NULL && keylen > 0) return -1;
  if (value == NULL && valuelen > 0) return -1;
  if (keyhash == 0) keyhash = 1;

  /* Guard the header + key rounding and the final value offset against
     size_t overflow before touching the allocator. */
  if (keylen > SIZE_MAX - sizeof(op_kv_header)) return -1;
  const size_t raw = sizeof(op_kv_header) + keylen;
  if (raw > SIZE_MAX - (OP_MAX_ALIGN - 1)) return -1;
  const size_t value_offset = ((raw + (OP_MAX_ALIGN - 1)) / OP_MAX_ALIGN) * OP_MAX_ALIGN;
  if (valuelen > SIZE_MAX - value_offset) return -1;

  unsigned char *block = (unsigned char *)malloc(value_offset + valuelen);
  if (block == NULL) return -1;

  op_kv_header *hdr = op_block_header(block);
  hdr->keylen = keylen;
  hdr->vallen = valuelen;
  unsigned char *dstkey = op_block_key(block);
  if (keylen > 0) memcpy(dstkey, key, keylen);
  if (valuelen > 0) memcpy(block + value_offset, value, valuelen);

  size_t mask = htbase->entries_mask;
  size_t idx = (size_t)keyhash & mask;
  for (;;) {
    op_hasht_slot *slot = &htbase->slots[idx];
    if (slot->hash == 0) {
      /* New key. Grow first if this insert would push load above 1/2. */
      if (htbase->numentries + 1 > htbase->capacity / 2) {
        if (op_hashtable_internal_grow(htbase) != 0) {
          free(block);
          return -1;
        }
        mask = htbase->entries_mask;
        idx = (size_t)keyhash & mask;
        while (htbase->slots[idx].hash != 0) {
          idx = (idx + 1) & mask;
        }
        slot = &htbase->slots[idx];
      }
      slot->hash = keyhash;
      slot->block = block;
      htbase->numentries++;
      return 0;
    }
    if (slot->hash == keyhash && op_slot_matches(slot, key, keylen)) {
      /* Overwrite: key and value were copied into the new block while the old
         block was still alive, so caller pointers aliasing it stay valid. */
      unsigned char *old = slot->block;
      slot->block = block;
      free(old);
      return 0;
    }
    idx = (idx + 1) & mask;
  }
}

void *op_hashtable_get_key_s(void *hasht, const void *key, size_t *vallen) {
  if (hasht == NULL || key == NULL) return NULL;
  op_hasht_base *htbase = (op_hasht_base *)hasht;
  const unsigned char *uckey = (const unsigned char *)key;
  size_t keylen = op_strlen_bytes(uckey) + 1;
  uint64_t keyhash = op_hashtable_internal_hash(uckey, keylen, htbase->seed);
  return (void *)op_hashtable_get_key_internal(htbase, uckey, keylen, keyhash, vallen);
}

void *op_hashtable_get_key_b(void *hasht, const void *key,
   size_t keylen, size_t *vallen) {
  if (hasht == NULL || key == NULL) return NULL;
  op_hasht_base *htbase = (op_hasht_base *)hasht;
  const unsigned char *uckey = (const unsigned char *)key;
  uint64_t keyhash = op_hashtable_internal_hash(uckey, keylen, htbase->seed);
  return (void *)op_hashtable_get_key_internal(htbase, uckey, keylen, keyhash, vallen);
}

unsigned char *op_hashtable_get_key_internal(op_hasht_base *htbase, const unsigned char *key,
   size_t keylen, uint64_t keyhash, size_t *vallen) {
  if (htbase == NULL) return NULL;
  if (keyhash == 0) keyhash = 1;
  op_hasht_slot *slot = op_slot_find(htbase, keyhash, key, keylen);
  if (slot == NULL) return NULL;
  const op_kv_header *hdr = op_block_header_const(slot->block);
  if (vallen != NULL) {
    *vallen = hdr->vallen;
  }
  return slot->block + op_value_offset(hdr->keylen);
}

int op_hashtable_del_s(void *hashtable, const void *key) {
  if (hashtable == NULL || key == NULL) return -1;
  const unsigned char *uckey = (const unsigned char *)key;
  op_hasht_base *htbase = (op_hasht_base *)hashtable;
  size_t keylen = op_strlen_bytes(uckey) + 1;
  uint64_t keyhash = op_hashtable_internal_hash(uckey, keylen, htbase->seed);

  return op_hashtable_delete_entry_internal(htbase, uckey, keylen, keyhash);
}

int op_hashtable_del_b(void *hashtable, const void *key, size_t keylen) {
  if (hashtable == NULL || key == NULL) return -1;
  const unsigned char *uckey = (const unsigned char *)key;
  op_hasht_base *htbase = (op_hasht_base *)hashtable;
  uint64_t keyhash = op_hashtable_internal_hash(uckey, keylen, htbase->seed);

  return op_hashtable_delete_entry_internal(htbase, uckey, keylen, keyhash);
}

int op_hashtable_delete_entry_internal(op_hasht_base *htbase, const unsigned char *key,
   size_t keylen, uint64_t keyhash) {
  if (htbase == NULL) return -1;
  if (keyhash == 0) keyhash = 1;
  size_t mask = htbase->entries_mask;
  size_t idx = (size_t)keyhash & mask;
  for (;;) {
    op_hasht_slot *slot = &htbase->slots[idx];
    if (slot->hash == 0) return -1;
    if (slot->hash == keyhash && op_slot_matches(slot, key, keylen)) break;
    idx = (idx + 1) & mask;
  }

  op_hasht_slot *slot = &htbase->slots[idx];
  free(slot->block);
  slot->block = NULL;
  slot->hash = 0;
  htbase->numentries--;

  /* Backward-shift deletion: pull later members of the probe cluster into
     the hole when moving them does not cross their home slot. No tombstones
     are left behind. */
  size_t hole = idx;
  size_t scan = (hole + 1) & mask;
  while (htbase->slots[scan].hash != 0) {
    uint64_t h = htbase->slots[scan].hash;
    size_t home = (size_t)h & mask;
    size_t dist_hole = (hole - home) & mask;
    size_t dist_scan = (scan - home) & mask;
    if (dist_hole < dist_scan) {
      htbase->slots[hole] = htbase->slots[scan];
      htbase->slots[scan].hash = 0;
      htbase->slots[scan].block = NULL;
      hole = scan;
    }
    scan = (scan + 1) & mask;
  }
  return 0;
}

int op_hashtable_foreachkey(void *hashtable, void *passthrough, int(*calleach)(void *, void *, size_t)) {
  if (hashtable == NULL) return -1;
  op_hasht_base *htbase = (op_hasht_base *)hashtable;
  for (size_t i = 0; i < htbase->capacity; i++) {
    op_hasht_slot *slot = &htbase->slots[i];
    if (slot->hash == 0) continue;
    const op_kv_header *hdr = op_block_header_const(slot->block);
    int rv = calleach(passthrough, (void *)op_block_key(slot->block), hdr->keylen);
    if (rv) return rv;
  }
  return 0;
}

int op_hashtable_foreachpair(void *hashtable, void *passthrough, int(*calleach)(void *, void *, size_t, void *, size_t)) {
  if (hashtable == NULL) return -1;
  op_hasht_base *htbase = (op_hasht_base *)hashtable;
  for (size_t i = 0; i < htbase->capacity; i++) {
    op_hasht_slot *slot = &htbase->slots[i];
    if (slot->hash == 0) continue;
    const op_kv_header *hdr = op_block_header_const(slot->block);
    int rv = calleach(passthrough, (void *)op_block_key(slot->block), hdr->keylen,
                      (void *)(slot->block + op_value_offset(hdr->keylen)), hdr->vallen);
    if (rv) return rv;
  }
  return 0;
}
