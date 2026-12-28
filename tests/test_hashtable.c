#include "op_hashtable.h"
#include "op_hashtable_internal.h"

#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(op_hasht_base) <= 64, "base must stay in one cache line");
_Static_assert(offsetof(op_hasht_base, slots) + sizeof(op_hasht_slot *) <= 32,
               "hot table fields must stay in the first 32 bytes");

/* Allocation interposers. The failure-injection build compiles hashtable.c with
   -Dmalloc=op_test_malloc -Dcalloc=op_test_calloc; these definitions stay in
   this translation unit so the macros do not rename our own calls. */
size_t op_test_malloc_calls = 0;
size_t op_test_calloc_calls = 0;
size_t op_test_fail_malloc_at = 0; /* 0 means never fail */
size_t op_test_fail_calloc_at = 0; /* 0 means never fail */

/* Set once a library malloc has gone through op_test_malloc, i.e. in the
   failure-injection build. Used to skip a huge-allocation case that ASan
   would abort on when no interposer is present. */
static int test_malloc_interposed = 0;

void *op_test_malloc(size_t size) {
  op_test_malloc_calls++;
  if (op_test_fail_malloc_at != 0 && op_test_malloc_calls == op_test_fail_malloc_at) {
    return NULL;
  }
  return malloc(size);
}

void *op_test_calloc(size_t count, size_t size) {
  op_test_calloc_calls++;
  if (op_test_fail_calloc_at != 0 && op_test_calloc_calls == op_test_fail_calloc_at) {
    return NULL;
  }
  return calloc(count, size);
}

/* foreachkey callbacks: count visits, or stop with 7 on the first entry. */
int test_callback_k0(void *passthrough, void *keyv, size_t keylen) {
  assert(keyv != NULL);
  assert(strlen((char *)keyv) + 1 == keylen); /* _s keys keep their NUL */
  (*(size_t *)passthrough)++;
  return 0;
}

int test_callback_k1(void *passthrough, void *keyv, size_t keylen) {
  (void)passthrough;
  (void)keyv;
  (void)keylen;
  return 7;
}

/* foreachpair callbacks: count visits, or stop with 7 on the first entry. */
int test_callback_kv0(void *passthrough, void *keyv, size_t keylen, void *valuev, size_t vallen) {
  assert(keyv != NULL);
  assert(strlen((char *)keyv) + 1 == keylen);
  assert(valuev != NULL);
  assert(vallen == strlen((char *)valuev) + 1);
  (*(size_t *)passthrough)++;
  return 0;
}

int test_callback_kv1(void *passthrough, void *keyv, size_t keylen, void *valuev, size_t vallen) {
  (void)passthrough;
  (void)keyv;
  (void)keylen;
  (void)valuev;
  (void)vallen;
  return 7;
}

static void test_core(void) {
  void *ht = op_hashtable_create();
  char key[32];
  char val[32];
  size_t vallen;
  void *got;
  int rv;

  assert(ht != NULL);

  /* 100 inserts force several rehashes of the 16-slot table. */
  for (int i = 0; i < 100; i++) {
    snprintf(key, sizeof key, "Key %d", i);
    snprintf(val, sizeof val, "Value %d", i);
    rv = op_hashtable_add_s(ht, key, val, strlen(val) + 1);
    assert(rv == 0);
  }
  assert(op_hashtable_entry_count(ht) == 100);

  for (int i = 0; i < 100; i++) {
    snprintf(key, sizeof key, "Key %d", i);
    snprintf(val, sizeof val, "Value %d", i);
    vallen = 0;
    got = op_hashtable_get_key_s(ht, key, &vallen);
    assert(got != NULL);
    assert(strcmp((char *)got, val) == 0);
    assert(vallen == strlen(val) + 1);
  }

  for (int i = 0; i < 100; i++) {
    snprintf(key, sizeof key, "Key %d", i);
    assert(op_hashtable_del_s(ht, key) == 0);
    assert(op_hashtable_get_key_s(ht, key, NULL) == NULL); /* vallen may be NULL */
  }
  assert(op_hashtable_entry_count(ht) == 0);

  op_hashtable_destroy(ht);
}

static void test_foreach(void) {
  void *ht = op_hashtable_create();
  char keys[5][8] = {"Key A", "Key B", "Key C", "Key D", "Key E"};
  size_t visits;

  assert(ht != NULL);
  for (int i = 0; i < 5; i++) {
    assert(op_hashtable_add_s(ht, keys[i], "Value", sizeof("Value")) == 0);
  }
  assert(op_hashtable_entry_count(ht) == 5);

  visits = 0;
  assert(op_hashtable_foreachkey(ht, &visits, test_callback_k0) == 0);
  assert(visits == 5);

  visits = 0;
  assert(op_hashtable_foreachpair(ht, &visits, test_callback_kv0) == 0);
  assert(visits == 5);

  assert(op_hashtable_foreachkey(ht, &visits, test_callback_k1) == 7);
  assert(op_hashtable_foreachpair(ht, &visits, test_callback_kv1) == 7);

  op_hashtable_destroy(ht);
}

static void test_binary_keys(void) {
  void *ht = op_hashtable_create();
  unsigned char key[3] = {'a', '\0', 'b'}; /* 3 bytes, embedded NUL */
  char value[] = "binary value";
  size_t vallen = 0;
  void *got;

  assert(ht != NULL);
  assert(op_hashtable_add_b(ht, key, sizeof key, value, sizeof value) == 0);
  got = op_hashtable_get_key_b(ht, key, sizeof key, &vallen);
  assert(got != NULL);
  assert(strcmp((char *)got, value) == 0);
  assert(vallen == sizeof value);

  op_hashtable_destroy(ht);
}

static void test_cross_family(void) {
  void *ht = op_hashtable_create();
  char key[] = "Key 1";
  char value[] = "Value 1";
  char key2[] = "Key 2";
  char value2[] = "Value 2";
  size_t vallen = 0;
  void *got;

  assert(ht != NULL);

  /* The two hash functions must agree on the documented length. */
  {
    size_t keylen = 0;
    uint64_t hash_s = op_hashtable_internal_fnv1a_s((const unsigned char *)key, &keylen);
    uint64_t hash_b = op_hashtable_internal_fnv1a((const unsigned char *)key,
      strlen(key) + 1);
    assert(keylen == strlen(key) + 1);
    assert(hash_s == hash_b);
  }

  /* The table's seeded word hash is deterministic, seed-dependent and
     sensitive to the trailing byte. */
  {
    const unsigned char *k = (const unsigned char *)key;
    size_t klen = strlen(key) + 1;
    uint64_t h1 = op_hashtable_internal_hash(k, klen, UINT64_C(0x1234));
    uint64_t h2 = op_hashtable_internal_hash(k, klen, UINT64_C(0x1234));
    uint64_t h3 = op_hashtable_internal_hash(k, klen, UINT64_C(0x1235));
    assert(h1 == h2);
    assert(h1 != h3);
    assert(op_hashtable_internal_hash(k, klen - 1, UINT64_C(0x1234)) != h1);
  }

  /* `_s` stores strlen + 1 bytes including the NUL; `_b` with the same
     length must find it and report the value length. */
  assert(op_hashtable_add_s(ht, key, value, sizeof value) == 0);
  got = op_hashtable_get_key_b(ht, key, strlen(key) + 1, &vallen);
  assert(got != NULL);
  assert(strcmp((char *)got, value) == 0);
  assert(vallen == sizeof value);

  /* The reverse direction works too: add with `_b`, look up with `_s`. */
  assert(op_hashtable_add_b(ht, key2, strlen(key2) + 1, value2, sizeof value2) == 0);
  got = op_hashtable_get_key_s(ht, key2, &vallen);
  assert(got != NULL);
  assert(strcmp((char *)got, value2) == 0);
  assert(vallen == sizeof value2);
  assert(op_hashtable_entry_count(ht) == 2);

  /* Deletes are cross-family as well. */
  assert(op_hashtable_del_b(ht, key, strlen(key) + 1) == 0);
  assert(op_hashtable_get_key_s(ht, key, NULL) == NULL);
  assert(op_hashtable_del_s(ht, key2) == 0);
  assert(op_hashtable_get_key_b(ht, key2, strlen(key2) + 1, NULL) == NULL);
  assert(op_hashtable_entry_count(ht) == 0);

  op_hashtable_destroy(ht);
}

static void test_overwrite(void) {
  void *ht = op_hashtable_create();
  size_t vallen = 0;
  void *got;

  assert(ht != NULL);
  assert(op_hashtable_add_s(ht, "k", "first", sizeof("first")) == 0);
  assert(op_hashtable_add_s(ht, "k", "second", sizeof("second")) == 0);
  assert(op_hashtable_entry_count(ht) == 1);

  got = op_hashtable_get_key_s(ht, "k", &vallen);
  assert(got != NULL);
  assert(strcmp((char *)got, "second") == 0);
  assert(vallen == sizeof("second"));

  op_hashtable_destroy(ht);
}

static void test_aligned_value(void) {
  void *ht = op_hashtable_create();
  int value = 0x12345678;
  size_t vallen = 0;
  void *got;

  assert(ht != NULL);
  /* A 1-byte key used to place the value at offset 1, a misaligned int. */
  assert(op_hashtable_add_b(ht, (void *)"a", 1, &value, sizeof value) == 0);
  got = op_hashtable_get_key_b(ht, (void *)"a", 1, &vallen);
  assert(got != NULL);
  assert(vallen == sizeof value);
  /* Dereference first so UBSan diagnoses the misaligned load explicitly. */
  assert(*(int *)got == 0x12345678);
  assert(((uintptr_t)got % _Alignof(int)) == 0);

  /* Every key length through the 8/4-byte hash steps and the block padding
     boundaries must still land the value on an int-aligned address. */
  for (size_t klen = 0; klen <= 40; klen++) {
    unsigned char key[40];
    int value2 = (int)(0x2000 + klen);
    for (size_t i = 0; i < klen; i++) {
      key[i] = (unsigned char)(i + 1);
    }
    assert(op_hashtable_add_b(ht, key, klen, &value2, sizeof value2) == 0);
    got = op_hashtable_get_key_b(ht, key, klen, &vallen);
    assert(got != NULL);
    assert(vallen == sizeof value2);
    assert(*(int *)got == value2);
    assert(((uintptr_t)got % _Alignof(int)) == 0);
  }

  op_hashtable_destroy(ht);
}

static void test_overwrite_alloc_failure(void) {
  void *ht = op_hashtable_create();
  size_t vallen = 0;
  void *got;
  size_t calls_before;
  int rv;

  assert(ht != NULL);
  assert(op_hashtable_add_s(ht, "k", "1", sizeof("1")) == 0);

  /* The next malloc is the replacement key/value block for the overwrite.
     The trigger only reaches the library in the failure-injection build;
     in the canonical build this is an ordinary, successful overwrite. */
  calls_before = op_test_malloc_calls;
  op_test_fail_malloc_at = calls_before + 1;
  rv = op_hashtable_add_s(ht, "k", "2", sizeof("2"));
  op_test_fail_malloc_at = 0;

  if (op_test_malloc_calls > calls_before) {
    /* Injection active: the replacement allocation failed. */
    test_malloc_interposed = 1;
    assert(rv == -1);
  } else {
    /* Canonical build: no interposer, so restore the original value. */
    assert(rv == 0);
    assert(op_hashtable_add_s(ht, "k", "1", sizeof("1")) == 0);
  }

  /* The failed overwrite must leave the original value intact. */
  got = op_hashtable_get_key_s(ht, "k", &vallen);
  assert(got != NULL);
  assert(strcmp((char *)got, "1") == 0);
  assert(vallen == sizeof("1"));

  op_hashtable_destroy(ht);
}

static void test_failed_add_keeps_table_consistent(void) {
  void *ht = op_hashtable_create();
  op_hasht_base *hb = (op_hasht_base *)ht;
  char collide[32];
  uint64_t base_hash;
  size_t base_index;
  size_t calls_before;
  int found = 0;
  int rv;

  assert(ht != NULL);
  assert(op_hashtable_add_s(ht, "base", "v", sizeof("v")) == 0);
  base_hash = op_hashtable_internal_hash(
      (const unsigned char *)"base", sizeof("base"), hb->seed);
  base_index = (size_t)base_hash & hb->entries_mask;
  for (int i = 0; i < 10000; i++) {
    snprintf(collide, sizeof collide, "c%d", i);
    if (((size_t)(op_hashtable_internal_hash((const unsigned char *)collide,
                                             strlen(collide) + 1, hb->seed) &
                  hb->entries_mask)) == base_index) {
      found = 1;
      break;
    }
  }
  assert(found);

  calls_before = op_test_malloc_calls;
  op_test_fail_malloc_at = calls_before + 1;
  rv = op_hashtable_add_s(ht, collide, "w", sizeof("w"));
  op_test_fail_malloc_at = 0;

  if (op_test_malloc_calls > calls_before) {
    assert(rv == -1);
    assert(op_hashtable_entry_count(ht) == 1);
    assert(op_hashtable_get_key_s(ht, "base", NULL) != NULL);
    assert(op_hashtable_add_s(ht, collide, "w", sizeof("w")) == 0);
  } else {
    assert(rv == 0);
  }
  assert(op_hashtable_entry_count(ht) == 2);
  assert(strcmp((char *)op_hashtable_get_key_s(ht, collide, NULL), "w") == 0);
  op_hashtable_destroy(ht);
}

static void test_length_overflow(void) {
  void *ht = op_hashtable_create();
  int rv;

  assert(ht != NULL);

  /* SIZE_MAX - 4 + 8 wraps to 3. Unguarded, malloc(3) succeeds and the
     huge memcpy overruns the buffer; the guard must reject it with -1.
     The public _b/_s helpers hash the key first, so call the declared
     internal function directly to reach the guard deterministically. */
  rv = op_hashtable_add_internal(ht, (const unsigned char *)"k", SIZE_MAX - 4,
    (const unsigned char *)"v", 8, 0);
  assert(rv == -1);

  /* valuelen == SIZE_MAX leaves no room for the key: reject it before any
     table lookup or allocation. */
  rv = op_hashtable_add_internal(ht, (const unsigned char *)"m", 1,
    (const unsigned char *)"v", SIZE_MAX, 2);
  assert(rv == -1);

  /* A large but non-wrapping sum is not a guard error: it must reach the
     allocator, which fails. Only the injection build can do this cheaply,
     because a real malloc of this size makes ASan abort. Forcing the
     interposer to fail lets us check that exactly one malloc was attempted. */
  if (test_malloc_interposed) {
    size_t mallocs_before = op_test_malloc_calls;
    op_test_fail_malloc_at = mallocs_before + 1;
    rv = op_hashtable_add_internal(ht, (const unsigned char *)"L", 1,
      (const unsigned char *)"v", SIZE_MAX / 2, 1);
    op_test_fail_malloc_at = 0;
    assert(rv == -1);
    assert(op_test_malloc_calls == mallocs_before + 1); /* reached malloc */
  }
  assert(op_hashtable_entry_count(ht) == 0);

  /* A zero-length value is legal and must be stored successfully. */
  rv = op_hashtable_add_internal(ht, (const unsigned char *)"z", 1,
    (const unsigned char *)"v", 0, 3);
  assert(rv == 0);
  assert(op_hashtable_entry_count(ht) == 1);
  {
    size_t vallen = 99;
    void *got = op_hashtable_get_key_internal(ht, (const unsigned char *)"z", 1, 3,
      &vallen);
    assert(got != NULL);
    assert(vallen == 0);
  }

  op_hashtable_destroy(ht);
}

static void test_create_alloc_failure(void) {
  void *ht;

  /* op_test_calloc_calls is cumulative across main(), so reset it before
     arming an absolute failure index: the first calloc creates the base
     struct and the second creates the slot array. */
  op_test_calloc_calls = 0;
  op_test_fail_calloc_at = 2;

  ht = op_hashtable_create();

  op_test_fail_calloc_at = 0; /* disarm immediately after the call */

  if (op_test_calloc_calls > 0) {
    /* Failure-injection build: the slot-array calloc failed, so create must
       return NULL. The base struct must be freed too, otherwise LeakSanitizer
       reports the lost allocation at process exit. */
    assert(ht == NULL);
  } else {
    /* Canonical build: no interposer is active, so create succeeds normally. */
    assert(ht != NULL);
    op_hashtable_destroy(ht);
  }
}

static void test_null_keys(void) {
  void *ht = op_hashtable_create();
  char value[] = "v";

  assert(ht != NULL);

  /* Key pointers must not be NULL: reject them with an error return rather
     than dereferencing them in the hash function. */
  assert(op_hashtable_add_s(ht, NULL, value, 1) < 0);
  assert(op_hashtable_add_b(ht, NULL, 1, value, 1) < 0);
  assert(op_hashtable_get_key_s(ht, NULL, NULL) == NULL);
  assert(op_hashtable_get_key_b(ht, NULL, 1, NULL) == NULL);
  assert(op_hashtable_del_s(ht, NULL) < 0);
  assert(op_hashtable_del_b(ht, NULL, 1) < 0);
  assert(op_hashtable_entry_count(ht) == 0);

  op_hashtable_destroy(ht);
}

static char *saved_key;

static int capture_key(void *ud, void *key, size_t keylen) {
  (void)ud;
  (void)keylen;
  saved_key = (char *)key;
  return 0;
}

static void test_overwrite_aliases_stored_pointers(void) {
  void *ht = op_hashtable_create();
  size_t vallen = 0;
  void *got;
  assert(ht != NULL);
  assert(op_hashtable_add_s(ht, "k", "first", sizeof("first")) == 0);

  /* Value pointer points inside the stored key/value block. */
  got = op_hashtable_get_key_s(ht, "k", &vallen);
  assert(got != NULL && vallen == sizeof("first"));
  assert(op_hashtable_add_b(ht, "k", sizeof("k"), got, vallen) == 0);
  got = op_hashtable_get_key_s(ht, "k", &vallen);
  assert(got != NULL && vallen == sizeof("first") && strcmp(got, "first") == 0);

  /* Key pointer is the stored key itself. */
  saved_key = NULL;
  assert(op_hashtable_foreachkey(ht, NULL, capture_key) == 0);
  assert(saved_key != NULL);
  assert(op_hashtable_add_s(ht, saved_key, "second", sizeof("second")) == 0);
  got = op_hashtable_get_key_s(ht, "k", &vallen);
  assert(got != NULL && vallen == sizeof("second") && strcmp(got, "second") == 0);

  op_hashtable_destroy(ht);
}

static void test_null_handles_and_values(void) {
  void *ht = op_hashtable_create();
  size_t visits = 0;
  assert(ht != NULL);

  assert(op_hashtable_add_s(NULL, "k", "v", 1) < 0);
  assert(op_hashtable_add_b(NULL, "k", 1, "v", 1) < 0);
  assert(op_hashtable_get_key_s(NULL, "k", NULL) == NULL);
  assert(op_hashtable_get_key_b(NULL, "k", 1, NULL) == NULL);
  assert(op_hashtable_del_s(NULL, "k") < 0);
  assert(op_hashtable_del_b(NULL, "k", 1) < 0);
  assert(op_hashtable_entry_count(NULL) == 0);
  assert(op_hashtable_foreachkey(NULL, &visits, test_callback_k0) < 0);
  assert(op_hashtable_foreachpair(NULL, &visits, test_callback_kv0) < 0);
  op_hashtable_internal_diag_dump(NULL);
  op_hashtable_destroy(NULL);

  assert(op_hashtable_add_s(ht, "k", NULL, 1) < 0);
  assert(op_hashtable_add_b(ht, "k", 1, NULL, 4) < 0);
  assert(op_hashtable_add_s(ht, "k", NULL, 0) == 0);
  op_hashtable_destroy(ht);
}

/* Find `want` keys other than `base` that land in the same bucket as `base`
   under the table's current seed and mask. Returns how many were found. */
static size_t find_bucket_colliders(op_hasht_base *hb, const char *base,
    char out[][32], size_t want) {
  size_t target;
  size_t found = 0;
  char candidate[32];

  target = (size_t)op_hashtable_internal_hash(
      (const unsigned char *)base, strlen(base) + 1, hb->seed) & hb->entries_mask;
  for (int i = 0; i < 100000 && found < want; i++) {
    snprintf(candidate, sizeof candidate, "c%d", i);
    if (((size_t)(op_hashtable_internal_hash((const unsigned char *)candidate,
                                             strlen(candidate) + 1,
                                             hb->seed) & hb->entries_mask)) ==
        target) {
      memcpy(out[found], candidate, sizeof candidate);
      found++;
    }
  }
  return found;
}

static void test_probe_cluster_delete(void) {
  void *ht = op_hashtable_create();
  op_hasht_base *hb = (op_hasht_base *)ht;
  char base[32] = {0};
  char keys[4][32];
  size_t mask_before;
  int found_base = 0;

  assert(ht != NULL);
  mask_before = hb->entries_mask;

  /* Find a base key that homes to the last slot so the collision cluster
     wraps around the end of the slot array. */
  for (int i = 0; i < 100000; i++) {
    snprintf(base, sizeof base, "b%d", i);
    if (((size_t)op_hashtable_internal_hash((const unsigned char *)base,
                                            strlen(base) + 1, hb->seed) &
         hb->entries_mask) == hb->entries_mask) {
      found_base = 1;
      break;
    }
  }
  assert(found_base);
  assert(find_bucket_colliders(hb, base, keys, 4) == 4);

  assert(op_hashtable_add_s(ht, base, "v", sizeof("v")) == 0);
  for (int i = 0; i < 4; i++) {
    assert(op_hashtable_add_s(ht, keys[i], "v", sizeof("v")) == 0);
  }
  assert(hb->numentries == 5);
  assert(hb->entries_mask == mask_before); /* no rehash at this load */

  /* Deleting the home slot shifts the wrapped cluster back; every other key
     must remain reachable. */
  assert(op_hashtable_del_s(ht, base) == 0);
  assert(hb->numentries == 4);
  assert(op_hashtable_get_key_s(ht, base, NULL) == NULL);
  assert(op_hashtable_del_s(ht, base) < 0); /* deleting a miss reports -1 */
  for (int i = 0; i < 4; i++) {
    assert(strcmp((char *)op_hashtable_get_key_s(ht, keys[i], NULL), "v") == 0);
  }

  /* Delete a middle member, then reinsert both removed keys. */
  assert(op_hashtable_del_s(ht, keys[1]) == 0);
  assert(hb->numentries == 3);
  for (int i = 0; i < 4; i++) {
    void *got = op_hashtable_get_key_s(ht, keys[i], NULL);
    if (i == 1) {
      assert(got == NULL);
    } else {
      assert(got != NULL && strcmp((char *)got, "v") == 0);
    }
  }
  assert(op_hashtable_add_s(ht, base, "v", sizeof("v")) == 0);
  assert(op_hashtable_add_s(ht, keys[1], "w", sizeof("w")) == 0);
  assert(hb->numentries == 5);
  assert(hb->entries_mask == mask_before);
  assert(strcmp((char *)op_hashtable_get_key_s(ht, keys[1], NULL), "w") == 0);

  /* Drain and refill: cluster deletions must not leave unusable slots. */
  assert(op_hashtable_del_s(ht, base) == 0);
  for (int i = 0; i < 4; i++) {
    assert(op_hashtable_del_s(ht, keys[i]) == 0);
  }
  assert(op_hashtable_entry_count(ht) == 0);
  assert(hb->numentries == 0);
  assert(op_hashtable_add_s(ht, base, "v", sizeof("v")) == 0);
  for (int i = 0; i < 4; i++) {
    assert(op_hashtable_add_s(ht, keys[i], "v", sizeof("v")) == 0);
  }
  assert(hb->numentries == 5);
  assert(hb->entries_mask == mask_before);
  for (int i = 0; i < 4; i++) {
    assert(op_hashtable_get_key_s(ht, keys[i], NULL) != NULL);
  }
  op_hashtable_destroy(ht);
}

static void test_rehash_alloc_failure_keeps_table_consistent(void) {
  void *ht = op_hashtable_create();
  op_hasht_base *hb = (op_hasht_base *)ht;
  char keys[9][16];
  size_t calls_before;
  int rv;

  assert(ht != NULL);
  /* The initial 16-slot table holds 8 entries before the next insert must
     grow it. */
  for (int i = 0; i < 8; i++) {
    snprintf(keys[i], sizeof keys[i], "k%d", i);
    assert(op_hashtable_add_s(ht, keys[i], "v", sizeof("v")) == 0);
  }
  snprintf(keys[8], sizeof keys[8], "k%d", 8);
  assert(op_hashtable_entry_count(ht) == 8);
  assert(hb->entries_mask == 0x0f);

  /* The ninth insert must rehash, whose calloc we now fail. */
  calls_before = op_test_calloc_calls;
  op_test_fail_calloc_at = calls_before + 1;
  rv = op_hashtable_add_s(ht, keys[8], "w", sizeof("w"));
  op_test_fail_calloc_at = 0;

  if (op_test_calloc_calls > calls_before) {
    /* Failure-injection build: rehash calloc failed. The add must report
       failure, leave counts/lookups untouched, and free its staged block. */
    assert(rv == -1);
    assert(op_hashtable_entry_count(ht) == 8);
    assert(hb->entries_mask == 0x0f);
    for (int i = 0; i < 8; i++) {
      assert(strcmp((char *)op_hashtable_get_key_s(ht, keys[i], NULL), "v") == 0);
    }
    assert(op_hashtable_get_key_s(ht, keys[8], NULL) == NULL);

    /* Retrying with the failure disarmed must succeed. */
    assert(op_hashtable_add_s(ht, keys[8], "w", sizeof("w")) == 0);
  } else {
    /* Canonical build: no interposer is active, so the rehash succeeds. */
    assert(rv == 0);
  }

  assert(op_hashtable_entry_count(ht) == 9);
  assert(hb->entries_mask == 0x1f);
  for (int i = 0; i < 8; i++) {
    assert(strcmp((char *)op_hashtable_get_key_s(ht, keys[i], NULL), "v") == 0);
  }
  assert(strcmp((char *)op_hashtable_get_key_s(ht, keys[8], NULL), "w") == 0);
  op_hashtable_destroy(ht);
}

static void test_grow_delete_reinsert(void) {
  void *ht = op_hashtable_create();
  enum { N = 512 };
  static char keys[N][16];
  size_t vallen = 0;

  assert(ht != NULL);
  for (int round = 0; round < 4; round++) {
    for (int i = 0; i < N; i++) {
      snprintf(keys[i], sizeof keys[i], "g%d-%d", round, i);
      assert(op_hashtable_add_s(ht, keys[i], "v", sizeof("v")) == 0);
    }
    assert(op_hashtable_entry_count(ht) == N);

    /* Delete every other key from a populated, grown table. */
    for (int i = 0; i < N; i += 2) {
      assert(op_hashtable_del_s(ht, keys[i]) == 0);
    }
    assert(op_hashtable_entry_count(ht) == N / 2);
    for (int i = 0; i < N; i++) {
      void *got = op_hashtable_get_key_s(ht, keys[i], &vallen);
      if (i % 2 == 0) {
        assert(got == NULL);
        assert(op_hashtable_del_s(ht, keys[i]) < 0);
      } else {
        assert(got != NULL);
        assert(strcmp((char *)got, "v") == 0);
        assert(vallen == sizeof("v"));
      }
    }

    for (int i = 1; i < N; i += 2) {
      assert(op_hashtable_del_s(ht, keys[i]) == 0);
    }
    assert(op_hashtable_entry_count(ht) == 0);
  }
  op_hashtable_destroy(ht);
}

static void test_seed_preserved_across_rehash(void) {
  void *ht = op_hashtable_create();
  op_hasht_base *hb = (op_hasht_base *)ht;
  char keys[9][16];
  uint64_t seed_before;
  size_t mask_before;
  void *value_before;

  assert(ht != NULL);
  seed_before = hb->seed;
  mask_before = hb->entries_mask;
  value_before = NULL;

  for (int i = 0; i < 9; i++) {
    snprintf(keys[i], sizeof keys[i], "key%d", i);
    assert(op_hashtable_add_s(ht, keys[i], "v", sizeof("v")) == 0);
    if (i == 0) {
      value_before = op_hashtable_get_key_s(ht, keys[0], NULL);
      assert(value_before != NULL);
    }
  }
  assert(hb->entries_mask != mask_before); /* rehash happened */
  assert(hb->seed == seed_before);

  assert(op_hashtable_entry_count(ht) == 9);
  for (int i = 0; i < 9; i++) {
    void *got = op_hashtable_get_key_s(ht, keys[i], NULL);
    assert(strcmp((char *)got, "v") == 0);
    if (i == 0) {
      /* Rehashing only moves slots; the key/value block never moves. */
      assert(got == value_before);
    }
  }
  op_hashtable_destroy(ht);
}

static void test_hash_mix_vectors(void) {
  assert(op_hashtable_internal_mix64(0, 0) == UINT64_C(0x0000000000000000));
  assert(op_hashtable_internal_mix64(1, 0) == UINT64_C(0xb456bcfc34c2cb2c));
  assert(op_hashtable_internal_mix64(0, 1) == UINT64_C(0xb456bcfc34c2cb2c));
  assert(op_hashtable_internal_mix64(UINT64_C(0x0123456789abcdef),
                                     UINT64_C(0xfedcba9876543210)) ==
         UINT64_C(0x64b5720b4b825f21));
  assert(op_hashtable_internal_mix64(UINT64_C(0x8000000000000000), 0) ==
         UINT64_C(0x8f780810af31a493));
}

static void test_word_hash_lengths(void) {
  unsigned char buf[48];
  unsigned char alt[48];
  for (size_t len = 0; len <= 40; len++) {
    for (size_t i = 0; i < len; i++) {
      buf[i] = (unsigned char)(i * 37u + (unsigned)len);
      alt[i] = buf[i];
    }
    uint64_t h = op_hashtable_internal_hash(buf, len, UINT64_C(0xabcdef));
    assert(h == op_hashtable_internal_hash(alt, len, UINT64_C(0xabcdef)));
    assert(h != op_hashtable_internal_hash(buf, len, UINT64_C(0xabcdee)));
    if (len > 0) {
      alt[len - 1] ^= 1u;
      assert(h != op_hashtable_internal_hash(alt, len, UINT64_C(0xabcdef)));
    }
  }
}

static void test_table_seeds_are_distinct(void) {
  void *a = op_hashtable_create();
  void *b = op_hashtable_create();
  op_hasht_base *ha = (op_hasht_base *)a;
  op_hasht_base *hb = (op_hasht_base *)b;
  assert(a != NULL && b != NULL);
  assert(ha->seed != 0);
  assert(hb->seed != 0);
  assert(ha->seed != hb->seed);
  op_hashtable_destroy(a);
  op_hashtable_destroy(b);
}

int main(void) {
  test_core();
  test_foreach();
  test_binary_keys();
  test_cross_family();
  test_overwrite();
  test_aligned_value();
  test_overwrite_alloc_failure();
  test_failed_add_keeps_table_consistent();
  test_length_overflow();
  test_create_alloc_failure();
  test_null_keys();
  test_overwrite_aliases_stored_pointers();
  test_null_handles_and_values();
  test_probe_cluster_delete();
  test_grow_delete_reinsert();
  test_rehash_alloc_failure_keeps_table_consistent();
  test_seed_preserved_across_rehash();
  test_hash_mix_vectors();
  test_word_hash_lengths();
  test_table_seeds_are_distinct();
  return 0;
}
