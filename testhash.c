#include "hashtable.h"

#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Allocation interposers. The failure-injection build compiles hashtable.c with
   -Dmalloc=op_test_malloc -Dcalloc=op_test_calloc; these definitions stay in
   this translation unit so the macros do not rename our own calls. */
size_t op_test_malloc_calls = 0;
size_t op_test_calloc_calls = 0;
size_t op_test_fail_malloc_at = 0; /* 0 means never fail */
size_t op_test_fail_calloc_at = 0; /* 0 means never fail */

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

  /* 100 inserts force several rehashes of the 16-bucket table. */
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
  const char *keys[5] = {"Key A", "Key B", "Key C", "Key D", "Key E"};
  size_t visits;

  assert(ht != NULL);
  for (int i = 0; i < 5; i++) {
    assert(op_hashtable_add_s(ht, (void *)keys[i], "Value", sizeof("Value")) == 0);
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

  op_hashtable_destroy(ht);
}

static void test_create_alloc_failure(void) {
  void *ht;
  size_t calls_before;

  /* op_test_calloc_calls is cumulative across main(): by the time this test
     runs it already exceeds 2, so arming an absolute trigger of 2 would never
     fire. Reset the counter to 0 BEFORE setting the trigger. */
  op_test_calloc_calls = 0;
  calls_before = op_test_calloc_calls; /* 0 */
  op_test_fail_calloc_at = 2;          /* 1st calloc = base struct, 2nd = node table */

  ht = op_hashtable_create();

  op_test_fail_calloc_at = 0; /* disarm immediately after the call */

  if (op_test_calloc_calls > calls_before) {
    /* Failure-injection build: the node-table calloc failed, so create must
       return NULL. The base struct must be freed too, otherwise LeakSanitizer
       reports the lost allocation at process exit. */
    assert(ht == NULL);
  } else {
    /* Canonical build: no interposer is active, so create succeeds normally. */
    assert(ht != NULL);
    op_hashtable_destroy(ht);
  }

  op_test_calloc_calls = 0; /* leave the counter clean for later tests */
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

int main(void) {
  test_core();
  test_foreach();
  test_binary_keys();
  test_overwrite();
  test_aligned_value();
  test_overwrite_alloc_failure();
  test_length_overflow();
  test_create_alloc_failure();
  test_null_keys();
  return 0;
}
