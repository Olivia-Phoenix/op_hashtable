#ifndef OP_HASHTABLE_H
#define OP_HASHTABLE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* op_hashtable is a self-growing hash table mapping arbitrary byte-string
   keys to arbitrary byte-string values. The table is not thread-safe;
   callers must serialize access. All pointers returned by this header are
   owned by the table unless documented otherwise.
*/

/* The function op_hashtable_create allocates and initializes a new empty
   hashtable instance. It returns a void pointer, which you should treat as
   a simple opaque handle, or NULL if the table could not be created.

   ** The hashtable library is responsible for and manages its own memory. **
*/
void *op_hashtable_create(void);

/* The function op_hashtable_destroy properly handles the deallocation of an
   existing hashtable. This includes walking the structure and deallocating
   all of the entries. After this function has been called, **all pointers
   to the memory formerly held by the hash table are invalid,** and accessing
   them is a use after free error. Passing NULL does nothing.
*/
void op_hashtable_destroy(void *htable);

/* The function op_hashtable_add_b adds an entry to the hash table, resizing
   if necessary. It takes a void pointer to the hashtable instance (the
   opaque handle), a pointer to the key, its length, a pointer to the value,
   and its length. Both the pointer to the key and the pointer to the value
   are void pointers, which allows this to be used with any data type. Be
   aware that these functions are 8 bit clean, so if you are using strings,
   you will need to allow for the storage used by the null terminator.

   The function op_hashtable_add_s handles the special case where the key is
   a string. It handles the length of the key automatically, avoiding the
   need to walk the key to determine its length.

   Both these functions make a copy of the key and value into new
   allocations. This memory is automatically managed by the library. If the
   value is large, and you wish to avoid allocation of a new copy, I
   recommend using a pointer to that structure as the value.

   If the key passed is the exact duplicate of an existing entry, the old
   entry is overwritten. After a successful overwrite, any key or value
   pointer previously returned for that key is invalid and must not be used.
   The key and value passed to an add may alias the stored entry being
   overwritten.

   These functions return 0 on success and -1 on error. A NULL hashtable
   handle, a NULL key, or a NULL value with valuelen > 0 is an error. A NULL
   value with valuelen == 0 is allowed and stores an empty value.
*/
int op_hashtable_add_b(void *htable, const void *key, size_t keylen,
                       const void *value, size_t valuelen);
/* `_s` stores and hashes `strlen(key) + 1` bytes, including the NUL
   terminator. A `_b` caller passing a C string must use that same length
   (`strlen + 1`); the two families then interoperate for the same key. */
int op_hashtable_add_s(void *htable, const void *key, const void *value,
                       size_t valuelen);

/* The function op_hashtable_get_key_b gets the value of a hashtable entry
   given its key. It takes as arguments the opaque handle of the hashtable
   instance, a pointer to the key, the length of the key, and a pointer to
   the variable which will receive the length of the value. It returns a
   pointer to the value and sets the length variable to the length of the
   value. If the hashtable handle or key is NULL, or the key is not found,
   it returns NULL. The length variable is only written when it is non-NULL
   and the key is found.

   The op_hashtable_get_key_s function is similar, but instead of taking the
   length of the key, it handles the common case where the key is a null
   terminated string, and walks the key to determine its length. */
void *op_hashtable_get_key_b(void *htable, const void *key, size_t keylen,
                             size_t *vallen);
/* Values are aligned for any C type, so a caller may cast the returned
   pointer to `int*`, `struct*`, etc. */
void *op_hashtable_get_key_s(void *htable, const void *key, size_t *vallen);

/* The function op_hashtable_del_b removes the entry for a key from the hash
   table. It takes the opaque handle to the hashtable, a pointer to the key
   and the length of that key. It returns 0 if the key is found (and the
   entry is deleted), and -1 if the key is not found or on error (including
   a NULL hashtable handle or key).

   op_hashtable_del_s is a similar function that assumes that key points to
   a string and walks key to determine its length. It is otherwise identical.
*/
int op_hashtable_del_b(void *htable, const void *key, size_t keylen);
int op_hashtable_del_s(void *htable, const void *key);

/* The function op_hashtable_foreachkey calls a user provided function for
   each populated entry in the hashtable. It takes the opaque handle of the
   hashtable, a void pointer (which will be passed through to the user
   provided function unchanged) and the user provided function. It walks
   through the hashtable, and for each populated entry, it calls the user
   provided function with three arguments. The first is a void pointer,
   which is passed through unaltered from the caller. The second is a
   pointer to the key, and the third is the key length. The function should
   return an int, which should be zero to continue processing or a nonzero
   value to terminate processing. The return value, if nonzero, is itself
   returned to the caller.

   The op_hashtable_foreachpair function is similar, but adds two additional
   arguments. These are a pointer to the value, and the length of that
   value. The function is otherwise identical.

   The key and value buffers passed to the callback are read-only and must
   not be modified by the callback. Adding to or removing entries from the
   hashtable in the callback function will produce undefined behavior. If
   the hashtable handle is NULL, these functions return -1.
*/
int op_hashtable_foreachkey(void *htable, void *passthrough,
                            int (*calleach)(void *, void *, size_t));
/* Keys returned by `foreachkey`/`foreachpair` are NUL-terminated when they
   were added with `_s`. */
int op_hashtable_foreachpair(void *htable, void *passthrough,
                             int (*calleach)(void *, void *, size_t,
                                             void *, size_t));

/* The op_hashtable_entry_count function takes as its sole argument the
   opaque handle to the hash table and returns the number of active entries
   in the table. Passing NULL returns 0.
*/
size_t op_hashtable_entry_count(void *htable);

#ifdef __cplusplus
}
#endif

#endif /* OP_HASHTABLE_H */
