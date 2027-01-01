# Three-way OLAP measurements

Kernel source commit `076b8d059a6775aaa29dc6ea2a8587fe06fc8bae` (short name `076b8d05`), Rayforce master `47cba340b8aceefe8528195c18d193ff72289899`, DuckDB main `cab8beba77501f2ee5cd8e2ec3f6f1ce09fee244`. The two original executables and libduckdb.so were reused from the previous experiment after checking their SHA-256 digests. No other timed program or build ran concurrently in this workspace.

* Debian 13, GCC/G++ 14.2, Xeon Platinum 8573C, four-CPU quota, 32 GiB. CPU 0 for single-thread tests and 0,2,3,4 for four-thread tests (caller included). CPUs 2 and 3 share L2. Cloud capacity and clock speeds can vary. Compare engines **within** the same run.
* All three use -O3 and -march=native. DuckDB uses NATIVE_ARCH, Release, -ffp-contract=fast and a shared library. Rayforce uses its release static library and native flags. VK uses C17, pthreads and -fopenmp-simd. No global fast-math in VK. Input generation, process launch, engine initialization, preparing statements, constructing and optimizing graphs, and scalar verification are outside the timer.
* The three programs share `bench/olap.h` and `bench/common.h`. Each sample starts a process, verifies every output, calibrates repetition count, times repeated execution with CLOCK_MONOTONIC_RAW targeting about 30 ms, then runs a separate verification call. Group outputs are compared by key. Input values and reference sums are exactly representable. No result is cached. Both input generation and validation are excluded for every engine.
* Each case runs 12 rounds, using every permutation of engine order twice. Case order is shuffled each round. Times are medians in milliseconds for 1,048,576 rows. Speedup divides the lower of the two baseline medians by the VK median. Wins count individual rounds where VK beat both. CSV summaries also contain the 25th and 75th percentiles. Use `python3 -B bench/verify.py results` and `python3 -B bench/verify.py results/repeat` from kernel/ to recompute and verify the tables.
* A six-round tuning trial (seed 991) preceded the measured runs. It identified false sharing in group16. The final implementation pads each worker's state and avoids recording presence on positive inputs. Nonpositive inputs mark presence so zero sums survive. Both measured runs used the same final binaries.

## Workloads

|Name|Computation|
|---|---|
|sum_product|Sum of price times discount|
|filter_sum|Same sum where day is in [365,730) and discount in [5,8), about 3.9% selected|
|group16|Sum price by 16 uniformly distributed integer keys|
|group64k|Sum price over 65,536 uniformly distributed keys|
|skew64k|Same domain with about 90% of rows at one key|
|join_sum|Inner join to 4,096 unique shuffled dimension keys and sum matched weights|

DuckDB executes a prepared query with a zero-copy table function and key bounds. Rayforce executes an optimized graph and reduces a materialized join column. VK receives typed columns, bounds and direct operator calls. Group output allocation and release, group state, and rebuilding the join lookup are included. VK fuses probe and reduction. It relies on known dense key domains, unique dimension keys, no NULLs, and a sum-only sink. VK returns zero on empty reduction. The original engines pay for more general semantics and execution wrappers. This comparison measures these specific computations, not universal database performance, isolated hash probes, or a full TPC benchmark.

## Primary run (seed 1268352339)

|Workload|Threads|DuckDB ms|Rayforce ms|VK ms|Speedup vs faster baseline|Wins vs both|
|---|---:|---:|---:|---:|---:|---:|
|sum_product|1|6.769|4.147|1.253|3.31×|12/12|
|sum_product|4|3.953|2.693|1.047|2.57×|12/12|
|filter_sum|1|11.705|19.262|2.113|5.54×|12/12|
|filter_sum|4|5.394|10.737|1.395|3.87×|12/12|
|group16|1|7.169|3.922|2.149|1.83×|12/12|
|group16|4|4.260|2.614|1.524|1.72×|11/12|
|group64k|1|44.063|9.289|5.024|1.85×|11/12|
|group64k|4|73.055|9.471|3.967|2.39×|12/12|
|skew64k|1|25.692|12.507|7.775|1.61×|10/12|
|skew64k|4|20.120|9.258|4.591|2.02×|12/12|
|join_sum|1|6.569|72.676|1.944|3.38×|11/12|
|join_sum|4|5.453|29.546|1.461|3.73×|12/12|

## Repeat (seed 772894250)

|Workload|Threads|DuckDB ms|Rayforce ms|VK ms|Speedup vs faster baseline|Wins vs both|
|---|---:|---:|---:|---:|---:|---:|
|sum_product|1|6.793|3.747|1.193|3.14×|12/12|
|sum_product|4|3.423|2.873|0.865|3.32×|12/12|
|filter_sum|1|11.198|19.129|1.886|5.94×|12/12|
|filter_sum|4|5.063|9.558|1.138|4.45×|12/12|
|group16|1|5.894|4.178|2.239|1.87×|12/12|
|group16|4|3.487|2.042|1.277|1.60×|12/12|
|group64k|1|45.646|9.380|5.046|1.86×|11/12|
|group64k|4|54.984|9.326|4.371|2.13×|12/12|
|skew64k|1|28.245|12.688|7.974|1.59×|11/12|
|skew64k|4|18.627|9.856|4.966|1.98×|11/12|
|join_sum|1|6.202|71.672|2.011|3.08×|12/12|
|join_sum|4|4.370|27.743|1.051|4.16×|12/12|

All 12 combinations led both baseline medians in each run. VK won 139/144 primary and 141/144 repeat comparisons. Across both runs the speedup over the faster median ranged from 1.59× to 5.94×. This is a result for bounded, in-memory workloads. Do not extrapolate it to unbounded key spaces, many-to-many joins, nullable expressions or concurrent queries.
