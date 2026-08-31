#include "hashtable.h"
#include <stdio.h>
#include <string.h>
#include <stddef.h>

int test_callback_k0(void *passthrough, void *keyv, size_t keylen);
int test_callback_k1(void *passthrough, void *keyv, size_t keylen);
int test_callback_kv0(void *passthrough, void *keyv, size_t keylen, void *valuev, size_t vallen);
int test_callback_kv1(void *passthrough, void *keyv, size_t keylen, void *valuev, size_t vallen);

int main(void) {
	void *hashtable;
	int rv;
	char keybuffer[25];
	// size_t keysize;
	size_t keylen;
	char valbuffer[25];
	size_t valsize;
	char *outstr;

	uint64_t hash;
	for (int i=0; i<150; i++) {
		snprintf(keybuffer, 25, "Key %i", i);
		hash = op_hashtable_internal_fnv1a_s((unsigned char *)keybuffer, &keylen);
		if ((hash & 0x0f)==2) printf("%s\n", keybuffer);
	}


	hashtable = op_hashtable_create();

	op_hashtable_internal_diag_dump(hashtable);
	puts("");

	op_hashtable_add_s(hashtable, "Key 19", "Value 19", 9);
	op_hashtable_add_s(hashtable, "Key 24", "Value 24", 9);
	op_hashtable_add_s(hashtable, "Key 33", "Value 33", 9);
	op_hashtable_add_s(hashtable, "Key 46", "Value 46", 9);
	
	op_hashtable_internal_diag_dump(hashtable);
	puts("");
	
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 19", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 24", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 33", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 46", NULL));
	puts("");
	
	op_hashtable_del_s(hashtable, "Key 33");
	
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 19", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 24", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 33", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 46", NULL));
	puts("");
	
	op_hashtable_del_s(hashtable, "Key 24");
	
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 19", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 24", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 33", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 46", NULL));
	puts("");
	
	op_hashtable_del_s(hashtable, "Key 19");
	
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 19", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 24", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 33", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 46", NULL));
	puts("");

	op_hashtable_internal_diag_dump(hashtable);

	op_hashtable_del_s(hashtable, "Key 46");
	
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 19", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 24", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 33", NULL));
	printf("%s \n", (char *)op_hashtable_get_key_s(hashtable, "Key 46", NULL));
	puts("");
	
	op_hashtable_internal_diag_dump(hashtable);

	for (size_t i=0; i<75; i++) {
		snprintf(keybuffer, 25, "Key %zu", i);
		valsize = snprintf(valbuffer, 25, "Value %zu", i);
		valsize++;
		rv = op_hashtable_add_s(hashtable, keybuffer, valbuffer, valsize);
		printf("%i\n", rv);
	}

	op_hashtable_internal_diag_dump(hashtable);
	
	for (size_t i=0; i<75; i++) {
		snprintf(keybuffer, 25, "Key %zu", i);
		outstr = (char *)op_hashtable_get_key_s(hashtable, keybuffer, &valsize);
		printf("%s %s %zu\n",keybuffer, outstr, valsize);
	}
	
	op_hashtable_internal_diag_dump(hashtable);

	for (size_t i=0; i<75; i++) {
		snprintf(keybuffer, 25, "Key %zu", i);
		rv = op_hashtable_del_s(hashtable, keybuffer);
		printf("%s %i\n",keybuffer, rv);
	}

	op_hashtable_internal_diag_dump(hashtable);

	op_hashtable_destroy(hashtable);
	
/*
//-------------------------------------
	hashtable = op_hashtable_create();

	hashtable_add_s(hashtable, "Key 17", "Value 17", 9);
	hashtable_add_s(hashtable, "Key 26", "Value 26", 9);
	hashtable_add_s(hashtable, "Key 38", "Value 38", 9);
	hashtable_add_s(hashtable, "Key 42", "Value 42", 9);

	rv = hashtable_foreachkey(hashtable, "foreachkey", &test_callback_k0);
	printf("%i\n", rv);
	
	puts("----");
	
	rv = hashtable_foreachkey(hashtable, "foreachkey", &test_callback_k1);
	printf("%i\n", rv);
	
	puts("----");
	
	rv = hashtable_foreachpair(hashtable, "foreachkv", &test_callback_kv0);
	printf("%i\n", rv);
	
	puts("----");

	rv = hashtable_foreachpair(hashtable, "foreachkv", &test_callback_kv1);
	printf("%i\n", rv);

	rv = hashtable_destroy(hashtable);
	printf("%i\n", rv);
*/	
}

int test_callback_k0(void *passthrough, void *keyv, size_t keylen) {
	printf("%s - %s, %zu\n", (char *)passthrough, (char *)keyv, keylen);
	return 0;
}

int test_callback_k1(void *passthrough, void *keyv, size_t keylen) {
	printf("%s - %s, %zu\n", (char *)passthrough, (char *)keyv, keylen);
	return 1;
}

int test_callback_kv0(void *passthrough, void *keyv, size_t keylen, void *valuev, size_t vallen) {
	printf("%s - %s, %zu - %s, %zu\n", (char *)passthrough, (char *)keyv, keylen, (char *)valuev, vallen);
	return 0;
}

int test_callback_kv1(void *passthrough, void *keyv, size_t keylen, void *valuev, size_t vallen) {
	printf("%s - %s, %zu - %s, %zu\n", (char *)passthrough, (char *)keyv, keylen, (char *)valuev, vallen);
	return 1;
}

