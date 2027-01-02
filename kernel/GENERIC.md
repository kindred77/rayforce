# Generic execution API

The original dense entry points are still available. Use the generic API in
`vk.h` for nullable vectors, runtime composition, sparse domains and duplicate
dimension keys. No database is linked into libvk.a.

## Column and batch lifetime

A batch is a row count and an array of equally long vectors. Data, indices and
bitmaps are borrowed and immutable. Supply valid backing storage, including
the full slice at `offset`. Keep children and their backing arrays live through
all uses of a dictionary, including hash probes. A flat vector points at an
array of int64_t or double. A constant points at one scalar with a logical row
count. Dictionary indices are size_t values relative to the child's logical
start. Bit 0 of word 0 represents row 0, 1 means valid. A null bitmap pointer
means all valid. Masks apply at each level, including to individual rows of
a constant. An invalid parent lane does not read an index or child. vk_read
rejects out-of-range indices on access and bounds a chain at 64 descriptors.
Check the returned status before the validity flag, and check validity before
reading the value. vk_materialize creates a flat vector in worker scratch.

## Memory and execution

Create a persistent vk_pool and a separate vk_memory with at least as many
worker arenas. Each arena is 64-byte aligned. The memory limit includes arena
capacity rounded to cache lines, memory metadata, hash tables, duplicate
chains and transient old-plus-new allocations during growth. vk_reserved and
vk_peak report requested bytes including internal allocation headers. The
limit excludes caller buffers, thread stacks, the scheduler, allocator
overheads, and allocations in the original dense APIs. It does not limit RSS.

Use one driver per pool and memory object. Do not nest scans or destroy state
during execution. A worker owns its arena. Standalone scratch is invalidated
by vk_reset, by a pipeline run on that worker or by destruction. In a callback,
allocate intermediates with vk_scratch(next->arena, bytes). They live until
the callback returns. Each downstream vk_emit rewinds only the downstream
allocations on return, so repeated emits recycle buffers while preserving
the producer's data. Never retain batch pointers in a consumer after return.

Define a stage as an operator callback plus a state pointer. A callback can
return VK_OK to consume or discard a batch, call vk_emit to forward one or more
batches, or use vk_select to emit a dictionary view of selected rows. Emissions
are synchronous, bounded by VK_BATCH, and use the call stack. Use per-worker
state for unsynchronized counters. Ordering across workers is unspecified.
The application supplies the stage list and column positions explicitly.

```c
// facts and dimension are vk_batch values with two I64 keys. Column 2
// of facts is the F64 measure. consume is an application vk_operator.
int aggregate(vk_pool *pool, vk_memory *memory, vk_batch facts, vk_batch dimension,
              vk_operator consume, void *state, atomic_int *status) {
    vk_keys keys = {2,{0,1}};
    vk_join *join = NULL;
    vk_groups *groups = NULL;
    int rc = vk_join_create(memory,&dimension,keys,keys,&join);
    if (!rc) rc = vk_groups_create(memory,keys,2,&groups);
    vk_stage stages[] = {{vk_join_push,join},{vk_groups_push,groups}};
    if (!rc) rc = vk_execute(pool,memory,&facts,stages,2,status);
    if (!rc) rc = vk_groups_finish(groups,&(vk_stage){consume,state},1,status);
    vk_groups_destroy(groups);
    vk_join_destroy(join);
    return rc;
}
```

A stage may signal VK_STOP or propagate any error. Pass NULL for an internal
status or supply an atomic_int initialized to VK_OK. An external thread can
request cancellation by changing VK_OK to VK_STOP with compare-exchange.
Workers check at batch boundaries and emissions. Long-running custom stages
can poll next->status. Hash construction is synchronous before vk_execute.
Cancellation is cooperative, with no rollback or resume. Wait for return
before clearing a status. Discard incomplete state after any nonzero return.
Release joins and groups before destroying their memory object.

## Hash semantics

* Keys are one through four signed 64-bit columns. Hash collisions are checked
  against complete tuples and null masks. Table size depends on observed
  distinct keys. There is no requirement for a known key range.
* vk_join_create indexes a borrowed build batch once. vk_join_push performs
  an inner equijoin and emits all matching pairs as dictionary vectors, probe
  columns first. Any null key component prevents a match. Many-to-many fanout
  is streamed in bounded batches. The immutable build can be reused.
* vk_groups_push is a blocking sink. One local table per worker can consume
  multiple input streams. Nulls group together by component. Call
  vk_groups_finish once to merge on the caller and push batches of keys,
  nullable SUM(F64), COUNT(value), COUNT(*) into another stage list. Null
  measures do not contribute to the sum. All-null groups have a null sum.
  Empty input emits no groups. Floating-point order may vary by worker.
* The memory limit is a hard allocation failure boundary. No disk spill,
  automatic repartitioning, text keys, outer joins or arbitrary aggregate
  expressions are implemented.

The runnable [complex workload](bench/complex.c) composes selection, two-key
join, projection, grouping and a materializing sink. See the
[scale report](results/generic/README.md) for workload definitions and limits.
