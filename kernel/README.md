# Standalone vector kernel

See the [layered benchmark](results/layers/README.md) for matched scheduling, physical execution and API comparisons.

This C17 prototype supports borrowed numeric columns. The [generic API](GENERIC.md) includes nullable vectors, budgeted worker arenas, composable push stages, composite grouping and many-to-many inner joins. See the [large-scale results](results/generic/README.md). The dense interfaces below accept non-null columns. The static library needs only libc and pthreads. No SQL or Rayfall runtime, parser, planner, optimizer, catalog, storage, or database library is linked. Only the comparison adapters in `bench/` depend on the original engines.

## Build and test

Run these commands from `kernel/` on Linux with GCC.

```sh
make test
make sanitizers
make vk-query
./vk-query 1 1048576 4 65536 0
```

The last command verifies a four-thread sum by key against an independent scalar result before and after timing. It prints elapsed nanoseconds and iteration count. The tests also cover uneven tails, empty input, duplicate dimension keys, missing matches, bounds, negative values, zero-sum groups, worker counts from one through four and exactly-once delivery.

To embed, copy `vk.h`, `internal.h`, `pool.c`, `operators.c`, `vector.c`, `pipeline.c`, `hash.c`, `Makefile` and the MIT license. Run `make libvk.a` and link the caller with `libvk.a -pthread`. The default build targets the local CPU. Rebuild on a different CPU or provide portable CFLAGS. SIMD reduction directives use GCC's -fopenmp-simd without the OpenMP runtime.

```c
#include "vk.h"

int example(void) {
    double a[] = {2, 3, 5}, b[] = {7, 11, 13}, result;
    vk_pool *pool = vk_create(4);
    if (!pool) return 1;
    int rc = vk_dot(pool, 3, a, b, NULL, &result);
    vk_destroy(pool);
    return rc || result != 112;
}
```

## Execution contract

* A pool has one driver and up to 64 participating threads including the caller. Calls are synchronous, non-reentrant and must be serialized per pool. Create it once, run operations, then destroy it when idle. The caller owns input and output buffers and keeps them valid until return.
* `vk_scan` divides input into 32,768-row tasks. Each worker pushes slices of at most 1,024 rows into a callback with a stable worker index. Use that index for local state. A callback can immediately push into another sink. Global order is unspecified. The pool supports at most UINT32_MAX tasks per invocation.
* The packed range claim and half-range work stealing adapt Rayforce's `src/core/pool.c`. The finite product follows `src/ops/expr.c` and `src/ops/internal.h`. The callback pipeline and vector masks borrow ideas from DuckDB's PipelineExecutor and BinaryExecutor. The prototype fuses the filter into the reduction and the dimension probe into its sink. It does not implement blocking, spill or asynchronous resumption.
* `vk_dot` computes a sum of products. The optional predicate is an intersection of two half-open ranges on an INT64 and a DOUBLE vector. The output for an empty reduction is zero. Inputs should be finite and arithmetic stay in range. Nonfinite products become NaN. Reassociation and worker merge order can change low bits for nonintegral data.
* `vk_group_sum` needs a known dense nonnegative key domain. It validates every key and emits sorted keys and sums into two caller arrays with capacity at least the domain size. Temporary state takes about 9 × (domain + 64) bytes per worker. A zero result is retained for present groups, including cancellation. Invalid keys return an error.
* `vk_join_sum` builds a direct lookup per invocation and computes the sum of matched dimension weights. Dimension keys must be unique and in range. Unmatched fact keys contribute zero. Temporary storage is about 9 × domain bytes. This is a specialized inner join reduction, with no general join result materialization.
* Every operation returns zero on success and -1 on error. Supply disjoint outputs. The core borrows vectors, uses stack partials and allocates temporary tables per invocation. It does not require the original database heaps or reference-counted value objects.

## Three-way comparison

See [results](results/README.md) for the measured run. The original benchmark is selected by building without DIRECT. The layered benchmark uses additional adapter hooks. To rebuild from pinned sources, use separate source archives from the two repositories, or clean checkouts of those commits. Run from `kernel/` with CMake 3.31, Ninja, GCC/G++ 14 and Python 3 available.

```sh
make vk-query
sh bench/baselines.sh /path/to/duckdb-source /path/to/rayforce-source /tmp/vk-baselines
python3 bench/compare.py /tmp/vk-baselines /tmp/vk-trial
```

The output directory must be new. The runner uses taskset on CPU 0 and CPUs 0,2,3,4 to match the original experiment. Adjust those masks for a different host. Use the same masks for all engines and stop competing builds. The baseline builder checks Git commits for checkouts. For archives verify the commit before extraction. Preserve the DuckDB build tree so the dynamic loader can find libduckdb.so.

The comparison measures the cost to produce the same answers from memory. The kernel entry points already know the operation and data types. The original engines execute prepared pipelines or graphs and have more general semantics. These results do not isolate SIMD instruction speed or predict arbitrary SQL performance.

Run the second series with `python3 bench/compare.py /tmp/vk-baselines /tmp/vk-repeat --seed 772894250`. Use `python3 -B bench/verify.py /tmp/vk-trial` to check the recorded timing arithmetic and execution orders for a 12-round comparison.
