#ifndef __HASHTABLE_H
#define __HASHTABLE_H true

#include <stdint.h>
#include <stddef.h>

typedef struct OP_HASHTABLE_NODE {
  size_t keylen;
  uint64_t keyhash;
  unsigned char* key;
  size_t vallen;
  unsigned char* value;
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

/* The function op_hashtable_create allocates and initializes a new empty hashtable
   instance. It returns a void pointer, which you should treat as as a simple opaque
   handle.
   
   ** The hashtable library is responsible for and manages its own memory. **
*/
void *op_hashtable_create(void);

/* The function op_hashtable_destroy properly handles the deallocation of an existing
   hashtable. This includes walking the structure and deallocating all of the entries.
   After this function has been called, **all pointers to the memory formerly held by the
   hash table are invalid,** and accessing them is a use after free error.
   Passing NULL does nothing.
*/
void op_hashtable_destroy(void *htable);

/* The function op_hashtable_add_b adds an entry to the hash table, resizing if necessary.
   It takes a void pointer to the hashtable instance (the opaque handle), a pointer to the
   key, its length, a pointer to the value, and its length. Both the pointer to the key 
   and the pointer to the value are void pointers, which allows this to be used with any
   data type. Be aware that these functions are 8 bit clean, so if you are using strings,
   you will need to allow for the storage used by the null terminator.

   The function op_hashtable_add_s handles the special case where the key is a string It
   handles the length of the key automatically, avoiding the need to walk the key to
   determine its length.

   Both these functions make a copy of the key and value into new allocations. This memory
   is automatically managed by the library. If the value is large, and you wish to avoid
   allocation of a new copy, I recommend using a pointer to that structure as the value.
   
   If the key passed is the exact duplicate of an existing entry, the old entry is 
   overwritten. After a successful overwrite, any key or value pointer previously
   returned for that key is invalid and must not be used.
   The key and value passed to an add may alias the stored entry being overwritten.

   These functions return 0 on success and -1 on error. A NULL hashtable handle,
   a NULL key, or a NULL value with valuelen > 0 is an error. A NULL value with
   valuelen == 0 is allowed and stores an empty value.
*/
/* `_s` stores and hashes `strlen(key) + 1` bytes, including the NUL terminator.
   A `_b` caller passing a C string must use that same length (`strlen + 1`);
   the two families then interoperate for the same key. */
int op_hashtable_add_b(void *htable, void* key, size_t keylen, void* value,
   size_t valuelen);
int op_hashtable_add_s(void *hashtable, void* key, void* value, size_t valuelen);

/* The function op_hashtable_get_key_b gets the value of a hashtable entry given its key.
   It takes as arguments the opaque handle of the hashtable instance, a pointer to the key,
   the length of the key, and a pointer to the variable which will receive the length of 
   the value. It returns a pointer to the value and sets the length variable to the length
   of the value. If the hashtable handle or key is NULL, or the key is not found,
   it returns null.
   
   The op_hashtable_get_key_s function is similar, but instead of taking the length of the
   key, it handles the common case where the key is a null terminated string, and walks the
   key to determine its length.    
*/
/* Values are aligned for any C type, so a caller may cast the returned pointer
   to `int*`, `struct*`, etc. */
void *op_hashtable_get_key_b(void *hasht, void *key, size_t keylen, size_t *vallen);
void *op_hashtable_get_key_s(void *hasht, void *key, size_t *vallen);

/* The function op_hashtable_foreachkey calls a user provided function for each populated
   entry in the hashtable. It takes the opaque handle of the hashtable, a void pointer 
   (which will be passed through to the user provided function unchanged) and the user 
   provided function. It walks through the hashtable, and for each populated entry, it 
   calls the user provided function with three arguments. The first is a void pointer, which
   is passed through unaltered from the caller. The second is a pointer to the key, and the
   third is the key length. The function should return an int, which should be a zero to 
   continue processing or a nonzero value to terminate processing. The return value, if 
   nonzero, is itself returned to the caller.
   
   The op_hashtable_foreachpair function is similar, but adds two additional arguments. These
   are a pointer to the value, and the second is the length of that value. The function is
   otherwise identical. 

   Adding to or removing entries from the hashtable in the callback function will produce 
   undefined behavior. If the hashtable handle is NULL, these functions return -1.
*/
/* Keys returned by `foreach` are NUL-terminated when they were added with `_s`. */
int op_hashtable_foreachkey(void *hashtable, void *passthrough, int(*calleach)(void *, void *, size_t));
int op_hashtable_foreachpair(void *hashtable, void *passthrough, int(*calleach)(void *, void *, size_t, void *, size_t));

/* The function op_hashtable_del_b removes the entry for a key from the hash  table. It
   takes the opaque handle to the hashtable, a pointer to the key and the length of that key.
   It returns 0 if the key is found (and the entry is deleted), and -1 if the key is not
   found or on error (including a NULL hashtable handle or key). 
   
   op_hashtable_del_s is a similar function that assumes that key points to a string and
   walks key to determine its length. It is otherwise identical.
*/ 
int op_hashtable_del_b(void *hashtable, void *key, size_t keylen);
int op_hashtable_del_s(void *hashtable, void *key);

/* The op_hashtable_entry_count function takes as its sole argument the opaque handle
   to the hash table and returns the number of active entries in the table.
   Passing NULL returns 0.
*/
size_t op_hashtable_entry_count(void *htable);


// This section declares internal funtions. These functions are unstable, and 
//   I strongly recommand not using them. 
uint64_t op_hashtable_internal_fnv1a(const unsigned char *input_str, size_t length);
uint64_t op_hashtable_internal_fnv1a_s(const unsigned char *input_str, size_t *length);
void op_hashtable_internal_diag_dump(void *htable);
int op_hashtable_add_internal(op_hasht_base* htbase, const unsigned char* key,
   size_t keylen, const unsigned char* value, size_t valuelen, uint64_t keyhash);
op_hasht_node *op_hashtable_internal_allocate_empty(op_hasht_base *htbase, uint64_t keyhash,
   const unsigned char*key, size_t keylen);
int op_hashtable_internal_check_eq(op_hasht_node *candidate, uint64_t keyhash,
   const unsigned char* key, size_t keylen);
int op_hashtable_internal_rehash(op_hasht_base *hasht);
unsigned char *op_hashtable_get_key_internal(op_hasht_base *htbase, const unsigned char *key,
  size_t keylen, uint64_t keyhash, size_t *vallen);
int op_hashtable_delete_entry_internal(op_hasht_base *htbase, const unsigned char *key,
   size_t keylen, uint64_t keyhash);


#endif
