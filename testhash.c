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

	uint64_t crc;
	for (int i=0; i<75; i++) {
		snprintf(keybuffer, 25, "Key %i", i);
		crc = crc_64_ecma_s((unsigned char *)keybuffer, &keylen);
		if ((crc & 0x0f)==2) printf("%s\n", keybuffer);
	}	

	hashtable = hashtable_new();

	hashtable_diag_dump(hashtable);

	hashtable_add_s(hashtable, "Key 17", "Value 17", 9);
	hashtable_add_s(hashtable, "Key 26", "Value 26", 9);
	hashtable_add_s(hashtable, "Key 38", "Value 38", 9);
	hashtable_add_s(hashtable, "Key 42", "Value 42", 9);
	
	hashtable_diag_dump(hashtable);
	
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 17", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 26", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 38", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 42", NULL));
	puts("");
	
	hashtable_del_s(hashtable, "Key 38");
	
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 17", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 26", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 38", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 42", NULL));
	puts("");
	
	hashtable_del_s(hashtable, "Key 26");
	
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 17", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 26", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 38", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 42", NULL));
	puts("");
	
	hashtable_del_s(hashtable, "Key 17");
	
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 17", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 26", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 38", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 42", NULL));
	puts("");

	hashtable_diag_dump(hashtable);

	
	hashtable_del_s(hashtable, "Key 42");
	
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 17", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 26", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 38", NULL));
	printf("%s \n", (char *)hashtable_get_key_s(hashtable, "Key 42", NULL));
	puts("");
	
	hashtable_diag_dump(hashtable);

	for (size_t i=0; i<75; i++) {
		snprintf(keybuffer, 25, "Key %zu", i);
		valsize = snprintf(valbuffer, 25, "Value %zu", i);
		valsize++;
		rv = hashtable_add_s(hashtable, keybuffer, valbuffer, valsize);
		printf("%i\n", rv);
	}

	hashtable_diag_dump(hashtable);
	
	for (size_t i=0; i<75; i++) {
		snprintf(keybuffer, 25, "Key %zu", i);
		outstr = (char *)hashtable_get_key_s(hashtable, keybuffer, &valsize);
		printf("%s %s %zu\n",keybuffer, outstr, valsize);
	}
	
	hashtable_diag_dump(hashtable);

	for (size_t i=0; i<75; i++) {
		snprintf(keybuffer, 25, "Key %zu", i);
		rv = hashtable_del_s(hashtable, keybuffer);
		printf("%s %i\n",keybuffer, rv);
	}

	hashtable_diag_dump(hashtable);

	rv = hashtable_destroy(hashtable);
	printf("%i\n", rv);

//-------------------------------------
	hashtable = hashtable_new();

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

