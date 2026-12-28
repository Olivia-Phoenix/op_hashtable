### **Project Summary**
`op_hashtable` is a lightweight, high-performance, and memory-efficient hash table implementation in C, featuring
**dynamic self-growing** capabilities. Designed to minimize memory fragmentation and allocation overhead, it
automatically grows its internal slot array as elements are added, keeping probe lengths short while maintaining
compact 16-byte slots for fast lookups.

---

### **Features**
1. **Self-Growing Mechanism**:
   - Internally manages a slot array, doubling it when the next insert would push the load factor above 50%,
     balancing probe length and memory usage. The table only grows; memory is reclaimed when `destroy` is called.
   - Structure limits preallocation of unused slots, reducing memory footprint compared to fixed-size tables.

2. **Performance Optimized**:
   - Uses **open addressing with linear probing** over a power-of-two array of 16-byte slots, leveraging CPU
cache locality and avoiding expensive modulo operations. Deletion uses backward-shift so no tombstones accumulate.
   - Uses joined allocations to minimize memory fragmentation: each entry is one block holding a small length
header, the key bytes and the 16-byte-aligned value. Slots hold only the full seeded hash and a block pointer.
   - Randomizes slot placement per table with an OS-provided 64-bit seed folded into a word-at-a-time
key hash, preventing hash flooding without a separate finalizer pass.
   - Supports **amortized constant-time average complexity** for insertions, deletions, and lookups (O(1)).

3. **Memory Efficiency**:
   - Tracks and manages memory allocation to avoid leaks and ensure garbage-free operation.
   - Compact design with minimal per-entry overhead. Creation allocates a 16-slot table; the slot array grows
     when the load factor would exceed 50%.
   - Resizing rehashes only the compact slot array; key/value blocks are not moved, so pointers returned before
     a rehash remain valid.

4. **Standard C Interface**:
   - C11 static library with one opaque public header (`include/op_hashtable.h`), no external dependencies.
   - Generic type support via `void*` and for keys and values.
   - The table is not thread-safe; callers must serialize access.

---

### **Use Cases**
- High-throughput applications (e.g., game servers, caching).
- Memory-constrained environments (minimal fragmentation, efficient resizing).
- Projects requiring a fast, reliable hash table without bloat.
- Systems needing minimal memory overhead for large datasets.

### **Layout**
- `include/op_hashtable.h` — public API: the opaque `void *` handle and the `op_hashtable_*` functions. This is the
  only header installed for consumers.
- `src/op_hashtable.c` — implementation.
- `src/op_hashtable_internal.h` — private structs, hash constants and internal declarations; not installed, and only
  the library source and its tests include it.
- `tests/test_hashtable.c` — white-box test suite.
- `bench/bench_hashtable.c` — black-box benchmark harness (built only when `OH_BUILD_BENCHMARKS=ON`).
- `CMakeLists.txt` — CMake build and CTest definitions (`op_hashtable` target; options `OH_WARNINGS`,
  `OH_WARNINGS_AS_ERRORS`, `OH_BUILD_TESTS`, `OH_BUILD_BENCHMARKS`).
- `CMakePresets.json` — shared configure, build and test presets for WSL/Linux (Clang 18 + Ninja) and
  Windows (Visual Studio 2022 MSVC ARM64).

### **Build**
The presets use Clang 18 + Ninja on WSL/Linux and Visual Studio 2022 MSVC ARM64 on Windows, with warnings
treated as errors. Both platforms expect the pinned dependency prefix provisioned by the sibling
`xmpp-build` repository: run `../xmpp-build/scripts/provision-deps.sh` in WSL/Linux
(`$HOME/.local/xmpp-deps`) or `../xmpp-build/scripts/provision-deps.ps1` on Windows
(`C:\Users\Olivi\Dev\deps\msvc-arm64`). `op_hashtable` itself has no external dependencies.

WSL/Linux (from WSL bash):
```sh
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug --output-on-failure
```
The other Linux presets are `linux-release` (asserts kept on), `linux-asan` (ASan+UBSan) and `linux-tsan`
(TSan); substitute the preset name in all three commands. The build produces the static library
`op_hashtable` and CTest runs two tests: `oh_hashtable` (normal build) and `oh_hashtable_inject` (library
built with `malloc`/`calloc` replaced by failing test interposers to cover allocation-failure paths).
Focused test: `ctest --preset linux-debug -R '^oh_hashtable$'`.

Benchmark harness (not built by default):
```sh
cmake --preset linux-release -DOH_BUILD_BENCHMARKS=ON
cmake --build --preset linux-release
./build/linux-release/bench_hashtable --workload all
```
`--help` lists the options; `--n`, `--keylen`, `--vallen`, `--rounds`, `--seed` and `--api s|b` vary the
workload. Workloads: `insert`, `get_hit_seq`, `get_hit_rand`, `get_miss`, `overwrite`, `iterate`,
`delete`, `churn`.

Windows (MSVC ARM64, from PowerShell):
```powershell
cmake --preset win-debug
cmake --build --preset win-debug
ctest --preset win-debug --output-on-failure
```

On POSIX the per-table seed comes from `getrandom()` with a `/dev/urandom` fallback, so no extra linker flags are
needed. On Windows it comes from `BCryptGenRandom`, so link `bcrypt` (for example `-lbcrypt`); the CMake `op_hashtable`
target links `bcrypt` privately on Windows automatically, and tests must link it too.

### **License**
This project is licensed under the **BSD 3-Clause License**, ensuring freedom to use, modify, and distribute while
retaining copyright notices and attributing the original author.

```text
BSD 3-Clause License

Copyright (c) 2024 Olivia Richer
All rights reserved.

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the
following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the
following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the
following disclaimer in the documentation and/or other materials provided with the distribution.
3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote
products derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED.
IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

### **Why This Matters**
- **Reduced Fragmentation**: Each entry is a single joined key/value allocation; the table itself is one flat
slot array.
- **Faster Lookups**: A maximum 50% load factor keeps linear-probe clusters short, and 16-byte slots put four
candidates on every cache line.
- **Minimal Boilerplate**: Byte-string keys are hashed directly with a per-table-seeded hash; no custom hash
function is required for the common cases.
- **Efficient Memory Usage**: Slots are 16 bytes each and growth rehashes only the slot array, not the stored
key/value blocks.

For detailed technical specs, see the [GitHub repository](https://github.com/olivia-phoenix/op_hashtable).
