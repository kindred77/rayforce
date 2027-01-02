// The statement supplies only the bound SUM function. Feed uncompressed
// BIGINT keys to the hash table, even if a plan would narrow them.
#include "duckdb/execution/operator/aggregate/physical_perfecthash_aggregate.hpp"
#include "duckdb/execution/perfect_aggregate_hashtable.hpp"
#include "duckdb/execution/physical_plan_generator.hpp"
#include "duckdb/storage/buffer_manager.hpp"
namespace direct {
using namespace duckdb;
static void group_only(ClientContext &ctx, PreparedStatementData &data) {
    const PhysicalOperator *node=&data.physical_plan->Root();
    while(node->type!=PhysicalOperatorType::PERFECT_HASH_GROUP_BY) {
        auto children=node->GetChildren();
        CHECK(children.size()==1);
        node=&children[0].get();
    }
    auto &op=node->Cast<PhysicalPerfectHashAggregate>();
    CHECK(op.aggregate_objects.size()==1 && op.required_bits.size()==1);
    DataChunk keys,vals,out;
    keys.InitializeEmpty({LogicalType::BIGINT});
    vals.InitializeEmpty({LogicalType::DOUBLE});
    out.Initialize(ctx,{LogicalType::BIGINT,LogicalType::DOUBLE});
    std::vector<int64_t> ids(k);
    std::vector<double> sums(k);
    for(int r=-1;r<3;r++) {
        auto start=now_ns();
        idx_t used=0;
        {
            PerfectAggregateHashTable ht(ctx,BufferAllocator::Get(ctx),{LogicalType::BIGINT},
                {LogicalType::DOUBLE},op.aggregate_objects,{Value::BIGINT(0)},op.required_bits);
            for(auto &cols:fact.blocks) {
                keys.data[0].Reference(cols[0]);
                vals.data[0].Reference(cols[1]);
                keys.SetCardinalityUnsafe(cols[0].size());
                vals.SetCardinalityUnsafe(cols[1].size());
                ht.AddChunk(keys,vals);
            }
            idx_t pos=0;
            for(;;) {
                out.Reset();
                ht.Scan(pos,out);
                if(!out.size()) break;
                CHECK(used+out.size()<=ids.size());
                out.Flatten();
                memcpy(ids.data()+used,FlatVector::GetData(out.data[0]),8*out.size());
                memcpy(sums.data()+used,FlatVector::GetData(out.data[1]),8*out.size());
                used+=out.size();
            }
        }
        auto dt=now_ns()-start;
        reset_check();
        for(idx_t i=0;i<used;i++) verify_row(ids[i],sums[i]);
        check_end();
        if(r>=0) printf("%lld\n",(long long)dt);
    }
}
}
