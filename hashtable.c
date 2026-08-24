#include "hashtable.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <stdio.h>

#include "gentab64.inc"

uint64_t crc_64_ecma(const unsigned char *input_str, size_t length) {
  uint64_t crc = 0;
	size_t offset = 0;

	if (input_str==NULL) {
		return crc;
	}
  for (offset = 0; offset < length; offset++) {
    crc = (crc << 8) ^ crc_tab64[ ((crc >> 56) ^ (uint64_t) input_str[offset]) & 0x00000000000000FFull ];
	}
	return crc;
}

uint64_t crc_64_ecma_s(const unsigned char *input_str, size_t *length) {
  uint64_t crc = 0;
	size_t offset=0;

	if (input_str==NULL) {
		return crc;
	}
	do {
    crc = (crc << 8) ^ crc_tab64[ ((crc >> 56) ^ (uint64_t) input_str[offset]) & 0x00000000000000FFull ];
		if (input_str[offset] == 0) break;
		offset++;
	} while (1);
	*length = offset+1;
	return crc;
}

void *hashtable_new(void) {
  hasht_base *htbase;
  htbase = (hasht_base *) calloc(1,sizeof(hasht_base));
  if (htbase == NULL) {
    return NULL;
  }

  htbase->maxentries = 16; //Number of hash buckets
  htbase->entries_mask = 0x0f; //Used for fast pseudo modulo
  htbase->maxextended = 4; //Number of collision table entries

  size_t allocsize = htbase->maxentries+htbase->maxextended;
  hasht_node* nodetable;
  nodetable = (hasht_node *) calloc(allocsize,sizeof(hasht_node));
  if (!nodetable) {
    return NULL;
  }
  htbase->entries = nodetable;

  return (void *) htbase;
}

int hashtable_destroy(void *htable) {
  hasht_base *htbase = (hasht_base *) htable;
  for (size_t i=0; i<(htbase->maxentries+htbase->maxextended); i++) {
    if (htbase->entries[i].key != NULL) {
      free(htbase->entries[i].key);
    }
  }
  free(htbase->entries);
  free(htbase);
  return 0;
}

void hashtable_diag_dump(void *htable) {
  hasht_base *htbase = (hasht_base *)htable;
  printf("numentries: %lld\n", htbase->numentries);
  printf("maxentries: %lld\n", htbase->maxentries);
  printf("numextended: %lld\n", htbase->numextended);
  printf("maxextended: %lld\n", htbase->maxextended);
  printf("entries_mask: %llB\n", htbase->entries_mask);
}

size_t hashtable_entry_count(void *htable) {
  hasht_base *htbase = (hasht_base *)htable;
  return htbase->numentries;
}

int hashtable_add_s(void *hashtable, void* key, void* value, size_t valuelen) {
  hasht_base* htbase = (hasht_base *) hashtable;
  unsigned char *uckey = (unsigned char *) key;
  unsigned char *ucvalue = (unsigned char *) value;
  size_t keylen = 0;
  uint64_t keyhash = crc_64_ecma_s(uckey, &keylen);

  return hashtable_add_internal(htbase, uckey, keylen, ucvalue, valuelen, keyhash);
}

int hashtable_add_b(void *htable, void* key, size_t keylen, void* value,
   size_t valuelen) {

  unsigned char *uckey = (unsigned char *) key;
  unsigned char *ucvalue = (unsigned char *) value;
  uint64_t keyhash = crc_64_ecma(uckey, keylen); //Hash the key
  hasht_base* htbase = (hasht_base *) htable;

  return hashtable_add_internal(htbase, uckey, keylen, ucvalue, valuelen, keyhash);
}


int hashtable_add_internal(hasht_base* htbase, const unsigned char* key,
   size_t keylen, const unsigned char* value, size_t valuelen, uint64_t keyhash) {

  hasht_node *target = hashtable_allocate_empty(htbase, keyhash, key, keylen);
  if (target == NULL) { //and allocate an entry. On collision, overwrite exact matches
    //printf("could not find entry\n");
    return -1;
  }

  unsigned char *kvblock = malloc(keylen+valuelen); //Allocate key and value
  if (kvblock==NULL) { //together in a single buffer
    return -1;
  }
  memcpy(kvblock, key, keylen);
  memcpy(&kvblock[keylen], value, valuelen);
  target->keylen = keylen;
  target->keyhash = keyhash;
  target->key = kvblock;
  target->vallen = valuelen;
  target->value = &kvblock[keylen];
  // Leave target->next pointer alone, as it's set in the allocation function
  return 0;
}

hasht_node *hashtable_allocate_empty(hasht_base *htbase, uint64_t keyhash,
    const unsigned char*key, size_t keylen) {

  uint64_t shorthash = keyhash & htbase->entries_mask;

  //Handle best case - there is a free entry in the table at the hash index
  hasht_node *candidate = &htbase->entries[shorthash];
  if (candidate->key==NULL) { //If entry is empty
    htbase->numentries++; //Increment number of filled entries
    candidate->next = NULL;
    return candidate; //and return
  }


  //Handle table collision - test for entry equality.
  //If equal - handle overwrite of value
  hasht_node *prev = NULL;
  while (candidate) { //this is a loop to follow the chain of next pointers
    if (hashtable_check_eq(candidate, keyhash, key, keylen)) { //If equal
      //fputs("=", stdout);
      free(candidate->key); //Free the key/value pair
      return candidate; //and return this entry to be reused
    }
    prev = candidate; //Otherwise, stash the address - we may need it to
                      //add an entry to the end of the chain
    candidate = candidate->next; //follow the chain of next pointers. NULL
                                 //pointer indicates last entry in chain
  }

  //We need to add an entry to the collision table
  if (htbase->numextended == htbase->maxextended) { //Is there room?
    if (hashtable_rehash(htbase) < 0) { //If not, rehash the table
      return NULL;
    }
    return hashtable_allocate_empty(htbase, keyhash, key, keylen); //And try again
  }
  //Otherwise, loop through the collision table looking for an empty entry
  for (size_t i=htbase->maxentries; i < (htbase->maxentries+htbase->maxextended); i++) {
    candidate = &htbase->entries[i];
    if (candidate->key == NULL) { //If we find one, add it to the chain
      prev->next=candidate;
      htbase->numentries++; //update the counters
      htbase->numextended++;
      candidate->next = NULL;
      return candidate; //and return that entry
    }
  }
  //fputs("Impossible\n", stdout);
  return NULL; //Should be unreachable
}

int hashtable_check_eq(hasht_node *candidate, uint64_t keyhash,
    const unsigned char* key, size_t keylen) {
  if (candidate->keyhash != keyhash) { //Fastpath- eliminate the impossibles quickly
    //fputs("0", stdout);
    return 0;
  }
  if (candidate->keylen != keylen) { //If it's not the same hash or length, it can't match
    //fputs("1", stdout);
    return 0;
  }
  return (memcmp(candidate->key, key, keylen) == 0); //Otherwise, do the slow compare for safety
}

int hashtable_rehash(hasht_base *hasht) {
  hasht_node *target=NULL;
  hasht_base temp_base = {};
  temp_base.maxentries = hasht->maxentries << 1; //Double the number of entries
  //Bit hack to add an extra 1 bit to the mask
  temp_base.entries_mask = (hasht->entries_mask << 1) | 0x01;
  temp_base.maxextended = hasht->maxextended << 1; //Double the collision table size

  //Allocate a replacement entries table
  size_t alloc_size = (temp_base.maxentries+temp_base.maxextended);
  temp_base.entries = (hasht_node *)calloc(alloc_size,sizeof(hasht_node));
  if (!temp_base.entries) {
    return -1;
  }

  //Move the old entries over to the new entries list
  //Go through the entire array including the collisions table
  for (size_t i=0; i<(hasht->maxentries+hasht->maxextended);i++){
    if (hasht->entries[i].key == NULL) { //Skip empty entries
      continue;
    }
    target = hashtable_allocate_empty(&temp_base, hasht->entries[i].keyhash,
      hasht->entries[i].key, hasht->entries[i].keylen); //Allocate new entry
    if (target == NULL) {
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
  hasht->entries = temp_base.entries;

  return 0;
}

void *hashtable_get_key_s(void *hasht, void *key, size_t *vallen) {
  size_t keylen = 0;
  hasht_base *htbase = (hasht_base *)hasht;
  unsigned char *uckey = (unsigned char *) key;
  uint64_t keyhash = crc_64_ecma_s(uckey, &keylen);
  return (void *)hashtable_get_key_internal(htbase, uckey, keylen, keyhash, vallen);
}

void *hashtable_get_key_b(void *hasht, void *key,
   size_t keylen, size_t *vallen) {
  hasht_base *htbase = (hasht_base *)hasht;
  unsigned char *uckey = (unsigned char *) key;
  uint64_t keyhash = crc_64_ecma(uckey, keylen);
  return (void *)hashtable_get_key_internal(htbase, uckey, keylen, keyhash, vallen);
}

unsigned char *hashtable_get_key_internal(hasht_base *htbase, const unsigned char *key,
   size_t keylen, uint64_t keyhash, size_t *vallen) {
  hasht_node *candidate=&htbase->entries[keyhash & htbase->entries_mask];
  if (candidate->key==NULL) {
    //printf("Not found\n");
    return NULL;
  }

  while (candidate) {
    if (hashtable_check_eq(candidate, keyhash, key, keylen) == 1) {
      if (vallen != NULL) {
        *vallen = candidate->vallen;
      }
      return candidate->value;
    }
    //printf(".");
    candidate = candidate->next;
  }
  //printf("Could not find\n");
  return NULL;
}

int hashtable_del_s(void *hashtable, void *key) {
  size_t keylen = 0;
  unsigned char *uckey = (unsigned char *) key;
  hasht_base *htbase = (hasht_base *)hashtable;
  uint64_t keyhash = crc_64_ecma_s(key, &keylen);

  return hashtable_delete_entry_internal(htbase, uckey, keylen, keyhash);
}

int hashtable_del_b(void *hashtable, void *key, size_t keylen) {
  unsigned char *uckey = (unsigned char *) key;
  hasht_base *htbase = (hasht_base *)hashtable;
  uint64_t keyhash = crc_64_ecma(key, keylen);

  return hashtable_delete_entry_internal(htbase, uckey, keylen, keyhash);
}

int hashtable_delete_entry_internal(hasht_base *htbase, const unsigned char *key,
   size_t keylen, uint64_t keyhash) {
  hasht_node *candidate = &htbase->entries[keyhash & htbase->entries_mask];
  if (candidate->key==NULL) {
    return -1; //Key not found
  }

  hasht_node *prev = NULL;
  while (candidate != NULL) {
    if (hashtable_check_eq(candidate, keyhash, key, keylen) == 1) {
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

  //If we're in a oveerflow bucket and there's no one chained after us
  if ((prev != NULL) && (candidate->next == NULL)) {
    prev->next = NULL; //Just nuke the pointer to us
    return 0; //and exit
  }

  //If we're in an overflow bucket in the middle of a chain
  if ((prev != NULL) && (candidate->next != NULL)) {
    prev->next = candidate->next; //Snap the pointer, cutting us out
    candidate->next = NULL; //Nuke our own next pointer
    return 0; //and exit
  }

  //If we're in a primary bucket, but there's a bucket chained after us
  if ((prev == NULL) && (candidate->next != NULL)) {
    //move the collision buffer entry into the main bucket
    hasht_node *next=candidate->next; //Save a copy of the pointer to the
                                      //bucket we're copying
    *candidate=*next; //Copy over ourself

    //zero collision buffer entry
    next->key = NULL; //clean up after ourself
    next->next = NULL;
    return 0; //and return
  }
  return -2; //Can't happen
}

int hashtable_foreachkey(void *hashtable, void *passthrough, int(*calleach)(void *, void *, size_t)) {
	hasht_base *htbase = (hasht_base*)hashtable;
	hasht_node *htnodes = htbase->entries;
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


int hashtable_foreachpair(void *hashtable, void *passthrough, int(*calleach)(void *, void *, size_t, void *, size_t)) {
	hasht_base *htbase = (hasht_base*)hashtable;
	hasht_node *htnodes = htbase->entries;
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

