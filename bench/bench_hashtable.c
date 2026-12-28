/* bench_hashtable.c — black-box benchmark harness for the op_hashtable API.
 *
 * Build with -DOH_BUILD_BENCHMARKS=ON:
 *   cmake --preset linux-release -DOH_BUILD_BENCHMARKS=ON
 *   cmake --build --preset linux-release
 *   ./build/linux-release/bench_hashtable --workload all
 *
 * Every workload operates through the public API only. Keys are fixed-length
 * buffers of `keylen` bytes (including the NUL terminator); each key encodes
 * its index in its last 8 characters as hex, so the keys are unique for
 * n < 2^32. `--api s` measures the NUL-terminated entry points, `--api b`
 * the explicit-length ones.
 */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "op_hashtable.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#endif

typedef struct {
  const char *workload;
  size_t n;
  size_t keylen;
  size_t vallen;
  size_t rounds;
  uint64_t seed;
  int use_s;
} bench_opts;

static uint64_t now_ns(void) {
#if defined(_WIN32)
  LARGE_INTEGER freq, ctr;
  QueryPerformanceFrequency(&freq);
  QueryPerformanceCounter(&ctr);
  double secs = (double)ctr.QuadPart / (double)freq.QuadPart;
  return (uint64_t)(secs * 1e9);
#else
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}

static uint64_t rng_next(uint64_t *state) {
  uint64_t x = *state;
  x ^= x >> 12;
  x ^= x << 25;
  x ^= x >> 27;
  *state = x;
  return x * 2685821657736338717ull;
}

/* Key i is `keylen` bytes: filler followed by 8 hex digits of i and a NUL. */
static void make_key(char *dst, size_t keylen, uint64_t idx) {
  static const char hex[] = "0123456789abcdef";
  for (size_t i = 0; i < keylen - 1; i++) {
    dst[i] = 'a';
  }
  for (size_t d = 0; d < 8; d++) {
    dst[keylen - 2 - d] = hex[(idx >> (4 * d)) & 0xfu];
  }
  dst[keylen - 1] = '\0';
}

static int add_entry(void *ht, const char *key, const void *val, size_t vallen,
                     size_t keylen, int use_s) {
  if (use_s) return op_hashtable_add_s(ht, key, val, vallen);
  return op_hashtable_add_b(ht, key, keylen, val, vallen);
}

static void *get_entry(void *ht, const char *key, size_t keylen, int use_s,
                       size_t *vallen) {
  if (use_s) return op_hashtable_get_key_s(ht, key, vallen);
  return op_hashtable_get_key_b(ht, key, keylen, vallen);
}

static int del_entry(void *ht, const char *key, size_t keylen, int use_s) {
  if (use_s) return op_hashtable_del_s(ht, key);
  return op_hashtable_del_b(ht, key, keylen);
}

static void make_perm(uint32_t *perm, size_t n, uint64_t *rng) {
  for (size_t i = 0; i < n; i++) perm[i] = (uint32_t)i;
  for (size_t i = n; i > 1; i--) {
    size_t j = (size_t)(rng_next(rng) % i);
    uint32_t t = perm[i - 1];
    perm[i - 1] = perm[j];
    perm[j] = t;
  }
}

static void *build_table(const bench_opts *o, const char *keys, const void *val,
                         size_t count, size_t *errors) {
  void *ht = op_hashtable_create();
  if (ht == NULL) {
    fprintf(stderr, "bench_hashtable: op_hashtable_create failed\n");
    exit(1);
  }
  for (size_t i = 0; i < count; i++) {
    if (add_entry(ht, keys + i * o->keylen, val, o->vallen, o->keylen,
                  o->use_s) != 0) {
      (*errors)++;
    }
  }
  return ht;
}

static void report(const char *name, size_t ops, uint64_t ns, uint64_t sum) {
  double nsop = ops ? (double)ns / (double)ops : 0.0;
  double mops = ns ? (double)ops * 1000.0 / (double)ns : 0.0;
  printf("%-14s %10zu %10.1f %10.2f   0x%016llx\n", name, ops, nsop, mops,
         (unsigned long long)sum);
}

static void run_insert(const bench_opts *o, const char *keys, const void *val,
                       int run, size_t *errors, uint64_t *sink) {
  if (!run) return;
  void *ht = op_hashtable_create();
  if (ht == NULL) {
    fprintf(stderr, "bench_hashtable: op_hashtable_create failed\n");
    exit(1);
  }
  uint64_t t0 = now_ns();
  for (size_t i = 0; i < o->n; i++) {
    if (add_entry(ht, keys + i * o->keylen, val, o->vallen, o->keylen,
                  o->use_s) != 0) {
      (*errors)++;
    }
  }
  uint64_t t1 = now_ns();
  size_t count = op_hashtable_entry_count(ht);
  if (count != o->n) (*errors)++;
  *sink ^= count;
  report("insert", o->n, t1 - t0, *sink);
  op_hashtable_destroy(ht);
}

static uint64_t run_hits(void *ht, const bench_opts *o, const char *keys,
                         const uint32_t *perm, int random, int run,
                         size_t *errors, uint64_t *sink) {
  if (!run) return 0;
  uint64_t t0 = now_ns();
  for (size_t r = 0; r < o->rounds; r++) {
    for (size_t j = 0; j < o->n; j++) {
      size_t i = random ? (size_t)perm[j] : j;
      size_t vl = 0;
      void *p = get_entry(ht, keys + i * o->keylen, o->keylen, o->use_s, &vl);
      if (p == NULL || vl != o->vallen) (*errors)++;
      *sink ^= (uint64_t)(uintptr_t)p;
    }
  }
  uint64_t t1 = now_ns();
  report(random ? "get_hit_rand" : "get_hit_seq", o->n * o->rounds, t1 - t0,
         *sink);
  return t1 - t0;
}

static void run_misses(void *ht, const bench_opts *o, const char *keys,
                       const uint32_t *perm, int run, size_t *errors,
                       uint64_t *sink) {
  if (!run) return;
  const char *absent = keys + o->n * o->keylen;
  uint64_t t0 = now_ns();
  for (size_t r = 0; r < o->rounds; r++) {
    for (size_t j = 0; j < o->n; j++) {
      size_t i = (size_t)perm[j];
      size_t vl = 0;
      void *p = get_entry(ht, absent + i * o->keylen, o->keylen, o->use_s, &vl);
      if (p != NULL) (*errors)++;
      *sink ^= (uint64_t)(uintptr_t)p;
    }
  }
  uint64_t t1 = now_ns();
  report("get_miss", o->n * o->rounds, t1 - t0, *sink);
}

static void run_overwrite(void *ht, const bench_opts *o, const char *keys,
                          const void *val, int run, size_t *errors,
                          uint64_t *sink) {
  if (!run) return;
  uint64_t t0 = now_ns();
  for (size_t r = 0; r < o->rounds; r++) {
    for (size_t i = 0; i < o->n; i++) {
      if (add_entry(ht, keys + i * o->keylen, val, o->vallen, o->keylen,
                    o->use_s) != 0) {
        (*errors)++;
      }
    }
  }
  uint64_t t1 = now_ns();
  size_t count = op_hashtable_entry_count(ht);
  if (count != o->n) (*errors)++;
  *sink ^= count;
  report("overwrite", o->n * o->rounds, t1 - t0, *sink);
}

static int on_pair(void *ctx, void *key, size_t keylen, void *value,
                   size_t vallen) {
  (void)key;
  (void)value;
  uint64_t *acc = (uint64_t *)ctx;
  acc[0]++;
  acc[1] += keylen;
  acc[2] += vallen;
  return 0;
}

static void run_iterate(void *ht, const bench_opts *o, int run, size_t *errors,
                        uint64_t *sink) {
  if (!run) return;
  uint64_t acc[3] = {0, 0, 0};
  uint64_t t0 = now_ns();
  for (size_t r = 0; r < o->rounds; r++) {
    acc[0] = 0;
    acc[1] = 0;
    acc[2] = 0;
    int rc = op_hashtable_foreachpair(ht, acc, on_pair);
    if (rc != 0 || acc[0] != o->n) (*errors)++;
    *sink ^= acc[1] + acc[2];
  }
  uint64_t t1 = now_ns();
  report("iterate", o->n * o->rounds, t1 - t0, *sink);
}

static void run_delete(void *ht, const bench_opts *o, const char *keys,
                       const uint32_t *perm, int run, size_t *errors,
                       uint64_t *sink) {
  if (!run) return;
  uint64_t t0 = now_ns();
  for (size_t j = 0; j < o->n; j++) {
    size_t i = (size_t)perm[j];
    if (del_entry(ht, keys + i * o->keylen, o->keylen, o->use_s) != 0) {
      (*errors)++;
    }
  }
  uint64_t t1 = now_ns();
  size_t count = op_hashtable_entry_count(ht);
  if (count != 0) (*errors)++;
  *sink ^= count;
  report("delete", o->n, t1 - t0, *sink);
}

static void run_churn(const bench_opts *o, const char *keys, const void *val,
                      const uint32_t *perm, int run, size_t *errors,
                      uint64_t *sink) {
  if (!run) return;
  void *ht = build_table(o, keys, val, o->n, errors);
  uint64_t t0 = now_ns();
  for (size_t j = 0; j < o->n; j++) {
    size_t i = (size_t)perm[j];
    if (del_entry(ht, keys + i * o->keylen, o->keylen, o->use_s) != 0) {
      (*errors)++;
    }
    const char *fresh = keys + (o->n + i) * o->keylen;
    if (add_entry(ht, fresh, val, o->vallen, o->keylen, o->use_s) != 0) {
      (*errors)++;
    }
  }
  uint64_t t1 = now_ns();
  size_t count = op_hashtable_entry_count(ht);
  if (count != o->n) (*errors)++;
  *sink ^= count;
  report("churn", 2 * o->n, t1 - t0, *sink);
  op_hashtable_destroy(ht);
}

static void usage(FILE *out) {
  fprintf(out,
          "usage: bench_hashtable [--workload NAME] [--n N] [--keylen K]\n"
          "                       [--vallen V] [--rounds R] [--seed S]\n"
          "                       [--api s|b]\n"
          "workloads: all, insert, get_hit_seq, get_hit_rand, get_miss,\n"
          "           overwrite, iterate, delete, churn\n"
          "defaults:  workload=all n=131072 keylen=24 vallen=32 rounds=5 seed=1 api=s\n");
}

static int parse_size(const char *s, size_t *out) {
  char *end = NULL;
  unsigned long long v = strtoull(s, &end, 0);
  if (s[0] == '\0' || end == NULL || *end != '\0') return -1;
  *out = (size_t)v;
  return 0;
}

static int parse_opts(int argc, char **argv, bench_opts *o) {
  o->workload = "all";
  o->n = 131072;
  o->keylen = 24;
  o->vallen = 32;
  o->rounds = 5;
  o->seed = 1;
  o->use_s = 1;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (strcmp(a, "--help") == 0) {
      usage(stdout);
      return 1;
    }
    if (strcmp(a, "--list") == 0) {
      printf("all insert get_hit_seq get_hit_rand get_miss overwrite iterate delete churn\n");
      return 1;
    }
    if (i + 1 >= argc) {
      fprintf(stderr, "bench_hashtable: missing value for %s\n", a);
      return -1;
    }
    const char *v = argv[++i];
    if (strcmp(a, "--workload") == 0) {
      o->workload = v;
    } else if (strcmp(a, "--n") == 0) {
      if (parse_size(v, &o->n) != 0) return -1;
    } else if (strcmp(a, "--keylen") == 0) {
      if (parse_size(v, &o->keylen) != 0) return -1;
    } else if (strcmp(a, "--vallen") == 0) {
      if (parse_size(v, &o->vallen) != 0) return -1;
    } else if (strcmp(a, "--rounds") == 0) {
      if (parse_size(v, &o->rounds) != 0) return -1;
    } else if (strcmp(a, "--seed") == 0) {
      char *end = NULL;
      o->seed = strtoull(v, &end, 0);
      if (v[0] == '\0' || end == NULL || *end != '\0') return -1;
    } else if (strcmp(a, "--api") == 0) {
      if (strcmp(v, "s") == 0) {
        o->use_s = 1;
      } else if (strcmp(v, "b") == 0) {
        o->use_s = 0;
      } else {
        return -1;
      }
    } else {
      fprintf(stderr, "bench_hashtable: unknown option %s\n", a);
      return -1;
    }
  }
  if (o->n == 0 || (uint64_t)o->n >= (1ull << 32) || o->keylen < 9 ||
      o->rounds == 0) {
    return -1;
  }
  return 0;
}

int main(int argc, char **argv) {
  bench_opts o;
  int pr = parse_opts(argc, argv, &o);
  if (pr > 0) return 0;
  if (pr < 0) {
    usage(stderr);
    return 2;
  }

  uint64_t rng = o.seed ? o.seed : 1;
  char *keys = (char *)malloc(2 * o.n * o.keylen);
  uint32_t *perm = (uint32_t *)malloc(o.n * sizeof *perm);
  unsigned char *val = (unsigned char *)malloc(o.vallen ? o.vallen : 1);
  if (keys == NULL || perm == NULL || val == NULL) {
    fprintf(stderr, "bench_hashtable: out of memory\n");
    free(keys);
    free(perm);
    free(val);
    return 1;
  }
  for (size_t i = 0; i < 2 * o.n; i++) {
    make_key(keys + i * o.keylen, o.keylen, (uint64_t)i);
  }
  for (size_t i = 0; i < o.vallen; i++) {
    val[i] = (unsigned char)(0x40 + (i % 0x30));
  }
  make_perm(perm, o.n, &rng);

  int all = strcmp(o.workload, "all") == 0;
  int do_insert = all || strcmp(o.workload, "insert") == 0;
  int do_hit_seq = all || strcmp(o.workload, "get_hit_seq") == 0;
  int do_hit_rand = all || strcmp(o.workload, "get_hit_rand") == 0;
  int do_miss = all || strcmp(o.workload, "get_miss") == 0;
  int do_overwrite = all || strcmp(o.workload, "overwrite") == 0;
  int do_iterate = all || strcmp(o.workload, "iterate") == 0;
  int do_delete = all || strcmp(o.workload, "delete") == 0;
  int do_churn = all || strcmp(o.workload, "churn") == 0;
  if (!(do_insert || do_hit_seq || do_hit_rand || do_miss || do_overwrite ||
        do_iterate || do_delete || do_churn)) {
    fprintf(stderr, "bench_hashtable: unknown workload %s\n", o.workload);
    usage(stderr);
    free(keys);
    free(perm);
    free(val);
    return 2;
  }

  size_t errors = 0;
  uint64_t sink = 0;
  printf("op_hashtable bench  n=%zu keylen=%zu vallen=%zu rounds=%zu api=%s\n",
         o.n, o.keylen, o.vallen, o.rounds, o.use_s ? "s" : "b");
  printf("%-14s %10s %10s %10s   %s\n", "workload", "ops", "ns/op", "Mops/s",
         "checksum");

  run_insert(&o, keys, val, do_insert, &errors, &sink);

  int need_table = do_hit_seq || do_hit_rand || do_miss || do_overwrite ||
                   do_iterate || do_delete;
  if (need_table) {
    void *ht = build_table(&o, keys, val, o.n, &errors);
    run_hits(ht, &o, keys, perm, 0, do_hit_seq, &errors, &sink);
    run_hits(ht, &o, keys, perm, 1, do_hit_rand, &errors, &sink);
    run_misses(ht, &o, keys, perm, do_miss, &errors, &sink);
    run_overwrite(ht, &o, keys, val, do_overwrite, &errors, &sink);
    run_iterate(ht, &o, do_iterate, &errors, &sink);
    run_delete(ht, &o, keys, perm, do_delete, &errors, &sink);
    op_hashtable_destroy(ht);
  }

  run_churn(&o, keys, val, perm, do_churn, &errors, &sink);

  if (errors != 0) {
    fprintf(stderr, "bench_hashtable: %zu verification errors\n", errors);
  }
  free(keys);
  free(perm);
  free(val);
  return errors != 0 ? 1 : 0;
}
