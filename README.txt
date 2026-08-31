### **Project Summary**
`op_hashmap` is a lightweight, high-performance, and memory-efficient hash table implementation in C, featuring
**dynamic self-growing** capabilities. Designed to minimize memory fragmentation and allocation overhead, it
automatically adjusts its internal buckets as elements are added, ensuring minimal wasted space while maintaining
optimal hash table density for fast lookups.

---

### **Features**
1. **Self-Growing Mechanism**:
   - Internally manages bucket arrays, dynamically resizing them (doubling/halving) to maintain a **low load
factor**, balancing speed and memory usage.
   - Structure limits preallocation of unused buckets, reducing memory footprint compared to fixed-size tables.

2. **Performance Optimized**:
   - Uses a **power-of-two resize strategy** for collision resolution, leveraging CPU cache locality and avoiding
expensive modulo operations.
   - Uses joined allocations to minimize memory fragmentation and maximize linear accesses to memory.
   - Supports **amortized constant-time average complexity** for insertions, deletions, and lookups (O(1)).

3. **Memory Efficiency**:
   - Tracks and manages memory allocation to avoid leaks and ensure garbage-free operation.
   - Compact design with minimal per-entry overhead. Creation allocates a minimum sized table (20 entries) and the table
     grows when 25% of the entries are collisions. 
   - The structure of the table eliminates the need to rehash entries when resizing.

4. **Standard C Interface**:
   - Header-only implementation with no dependencies outside the c standard library.
   - Generic type support via `void*` and for keys and values.

---

### **Use Cases**
- High-throughput applications (e.g., game servers, caching).
- Memory-constrained environments (minimal fragmentation, efficient resizing).
- Projects requiring a fast, reliable hash table without bloat.
- Systems needing minimal memory overhead for large datasets.

---

### **API Example**
```c
#include <string.h>
#include <stdio.h>

#define OP_HASHMAP_IMPLEMENTATION 1
#include "op_hashmap.h"

int main() {
    void *map;
    map = op_hashmap_init();

    // Insertion
    int key = 42;
    const char *value = "hello";
    op_hashmap_set(map, &key, sizeof(int), value, strlen(value));

    // Lookup
    const char *val = op_hashmap_get(map, &key, sizeof(int));
    if (val) printf("Value: %s\n", val);

    // Iteration (using user-defined callback)
    op_hashmap_foreach(map, [](void *key, void *value, void *udata) {
        printf("Key: %d, Value: %s\n", *(int*)key, *(char**)value);
    }, NULL);

    // Cleanup
    op_hashmap_free(&map);
    return 0;
}
```

---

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

---

### **GitHub Structure**
- **Repository**: `olivia-phoenix/op_hashmap`
- **README**: Includes this summary, usage examples, build instructions, and license snippet.
- **Files**:
  - `op_hashmap.h`: Header file with the complete implementation.
  - `tests/op_hashmap_test.c`: Unit tests (e.g., stress testing, edge cases).
  - `.gitignore`: Standard C project ignores (e.g., build artifacts, IDE files).

---

### **Why This Matters**
- **Reduced Fragmentation**: Self-growing avoids fragmented memory allocations.
- **Faster Lookups**: Low load factor minimizes collisions and ensures cache-friendly probing.
- **Minimal Boilerplate**: No need for custom hash functions for common types (strings handled via pointer
hashing).
- **Efficient Memory Usage**: Optional compression feature for large tables significantly reduces memory overhead.

For detailed technical specs, see the [GitHub repository](https://github.com/olivia-phoenix/op_hashmap).
