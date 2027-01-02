# OLAP at 10M and 100M rows

All measurements used a Xeon Platinum 8573C, Debian 13, GCC/G++ 14.2, a four-CPU quota, 32 GiB cgroup memory limit and taskset mask 0,2,3,4. Cores are shared with other cloud workloads. Values are wall-time medians. Small changes and differences across separate experiments should not be attributed to a single code change.

## Reproduction and checks

Use the pinned database sources and benchmark binaries described in [the earlier comparison](../README.md). VK1 is the unmodified executable from e962fa95. VK2 is the expanded kernel. The numeric comparison used 5175dd86 and the generic comparison used cf26b23a. Relinking the numerical program at cf26b23a produced the same digest. Run in kernel/ on an idle machine after building the database baselines into a separate directory. Use a fresh, absent destination directory. Adjust the taskset mask in both Python drivers for a different host.

```sh
make test sanitizers vk-query vk-complex
make db-complex DUCKDB=/path/to/duckdb-source
python3 -B bench/scale.py /tmp/vk-baselines /path/to/vk1/vk-query /tmp/scale
python3 -B bench/complex.py /tmp/scale/complex.csv
python3 -B bench/report.py /tmp/scale
```

To rebuild VK1, extract the kernel subdirectory of the previous commit to a new directory and run make vk-query there. Both suites use synthetic columns generated outside the timer. There is no disk I/O in the measured operators. All output groups, sums and counts are checked against an independent scalar reference. Original programs use prebuilt graphs or prepared statements. VK uses explicit typed operator calls.

### Reading the two suites

1. **Numeric fast paths** use the prior six cases with 10,000,000 and 100,000,000 rows. Each program runs four times per case in separate processes. A random initial engine order rotates once per round so each engine occupies each position once. Each process performs checked warmup, repetition calibration, timed calls, and a final checked execution. VK1 and VK2 both use the dedicated dense operators. A negative percentage in the last column means VK2 took less time. The runs do not establish that passing all data through generic callbacks has zero overhead.
2. **Generic pipeline** uses new composite-key workloads and compares VK2 with a separately compiled DuckDB adapter. Neither VK1 nor the previous Rayforce benchmark adapter implements these expressions. The DuckDB and VK2 programs use the same generator and oracle. Each process performs one warmup and three checked timed executions. Program order is shuffled per case. These are exploratory timings, with less protection against host drift than the rotated suite.

### Generic workload details

The fact table uses two signed sparse INT64 keys and nullable DOUBLE prices, with one null every 32 rows. The synthetic domain consists of 128 regions times 512 products. The dimension omits every nineteenth key and has two rows per other key. No key range is supplied to the hash operators. The grouped outputs include SUM, COUNT(value) and COUNT(*).

* **sparse** groups by both original keys and sums price.
* **filtered_join** selects price ≥ 500, joins on both keys, multiplies price by weight and groups by region and category.
* **expand_join** omits the filter. Every matched row contributes twice, including nullable measures for COUNT(*). VK2 streams the output in 1,024-row dictionary batches directly into projection and aggregation.

VK timings include building and freeing the hash index, worker tables, merge, and writing output to a caller buffer. DuckDB times prepared execution through materialization, with result fetching and disposal outside the timer. Verification happens outside the timer for both programs. The 128 MiB VK budget covers temporary arenas, hash state, and internal headers. Process peak RSS includes borrowed inputs, the benchmark, and reference data. RSS is a high-water mark, not live allocation. The original dense entry points are outside the generic budget.

## Original OLAP operators, four threads

|Rows|Workload|DuckDB ms|Rayforce ms|VK1 ms|VK2 ms|VK2 vs faster database|VK2 time vs VK1|
|---:|---|---:|---:|---:|---:|---:|---:|
|10000000|sum_product|24.67|81.61|8.81|10.33|2.39×|+17.2%|
|10000000|filter_sum|38.32|169.65|15.00|14.55|2.63×|-3.0%|
|10000000|group16|32.67|20.21|14.02|13.25|1.53×|-5.5%|
|10000000|group64k|224.31|73.12|17.94|18.69|3.91×|+4.1%|
|10000000|skew64k|133.09|63.05|18.71|19.46|3.24×|+4.0%|
|10000000|join_sum|22.62|462.82|6.39|7.25|3.12×|+13.6%|
|100000000|sum_product|292.25|923.15|114.00|114.10|2.56×|+0.1%|
|100000000|filter_sum|390.39|1824.11|255.27|176.49|2.21×|-30.9%|
|100000000|group16|285.40|252.48|147.59|145.55|1.73×|-1.4%|
|100000000|group64k|1541.02|362.48|156.36|172.00|2.11×|+10.0%|
|100000000|skew64k|811.91|415.88|187.90|200.61|2.07×|+6.8%|
|100000000|join_sum|201.82|4186.14|93.79|89.46|2.26×|-4.6%|

## Generic hash pipeline, four threads

|Rows|Workload|Groups|Aggregate inputs|DuckDB ms|VK2 ms|DuckDB time / VK2 time|VK pool peak MiB|VK peak RSS MiB|
|---:|---|---:|---:|---:|---:|---:|---:|---:|
|10000000|sparse|65536|10000000|250.96|217.35|1.15×|45.00|303.5|
|10000000|filtered_join|3968|4489540|178.29|303.75|0.59×|13.95|254.9|
|10000000|expand_join|3968|18947978|575.74|819.86|0.70×|13.95|254.9|
|100000000|sparse|65536|100000000|2314.35|1970.46|1.17×|45.00|2374.2|
|100000000|filtered_join|3968|44912524|1733.09|2871.84|0.60×|13.95|2325.3|
|100000000|expand_join|3968|189478024|5944.51|7715.57|0.77×|13.95|2325.5|

## Interpretation

The dense fast paths retained the lead over both databases in all twelve
size/workload pairs. Relative to VK1, elapsed time varied from -30.9% to
+17.2%. The largest slowdown was the 10M product sum, while the same
operation at 100M was within 0.1%. Only four rotations were measured.
The scale run does not establish the cause of the difference.

The sparse two-key group outperformed DuckDB at both sizes. The general
join pipelines were slower. The unfiltered 100M case pushed 189,478,024
matches into 3,968 groups using 13.95 MiB of internal pool space. Dictionary
indirection, the user projection and repeated hashing are candidates for
profiling. These timings alone do not isolate their individual costs.
