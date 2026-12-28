# AGENTS.md — op_hashtable

C11 static hash table library (target `op_hashtable`), local-only repo, no remote.

- **Layout:** `include/op_hashtable.h` is the only public header (opaque `void *`
  handle, `const`-correct `op_hashtable_*` functions, `<stddef.h>` only);
  `src/op_hashtable_internal.h` holds the private structs, hash constants and
  helpers, included only by `src/op_hashtable.c` and `tests/test_hashtable.c`;
  `src/op_hashtable.c` is the implementation; `tests/test_hashtable.c` is the
  white-box test suite; `bench/bench_hashtable.c` is the black-box benchmark
  harness (built only with `-DOH_BUILD_BENCHMARKS=ON`, not registered with CTest).
- **Presets:** `linux-debug`, `linux-release`, `linux-asan`, `linux-tsan` and
  `win-debug`, all with `OH_WARNINGS_AS_ERRORS=ON`. From the repo: `cmake --preset <p>`,
  `cmake --build --preset <p>`, `ctest --preset <p> --output-on-failure`
  (focused adds a regex, e.g. `-R '^oh_hashtable$'`); or run
  `../xmpp-build/scripts/run-tests.sh` / `run-tests.ps1`.
  The per-table seed uses `BCryptGenRandom`, so the `op_hashtable` target links
  `bcrypt` PRIVATE on Windows.
- **Internal design invariants:** open addressing with linear probing over
  `op_hasht_slot { uint64_t hash; unsigned char *block; }` (16 bytes; `hash == 0`
  is empty and stored hashes are never zero). The table grows when the next
  insert would exceed 50% load; deletion uses backward-shift with no tombstones.
  Each entry block is `[size_t keylen][size_t vallen][key bytes][pad][value]`
  with the value at a `max_align_t` offset; blocks never move on rehash, so value
  pointers survive growth. The seeded word hash is `op_hashtable_internal_hash`;
  the FNV-1a/mix64 helpers are legacy test utilities only.
- **Tests:** `oh_hashtable` (normal build) and `oh_hashtable_inject` (library
  object rebuilt with `malloc`/`calloc` replaced by failing test interposers for
  allocation-failure paths). White-box tests cover probe-cluster deletion across
  wraparound, rehash allocation failure, seed preservation, and value alignment.
- **Consumer pattern:** set `OP_HASHTABLE_DIR` (default `../op_hashtable`), guard
  with `if(NOT TARGET op_hashtable)`, set `OH_BUILD_TESTS OFF`, `add_subdirectory`
  into the consumer's binary dir, then link `op_hashtable` PRIVATE. `OH_BUILD_TESTS`
  defaults to top-level only, so consumer builds never register `oh_hashtable*`.
