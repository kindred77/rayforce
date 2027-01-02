// SPDX-License-Identifier: MIT
// A comparison-only, zero-copy table function. No database headers in libvk.
#include "duckdb.hpp"
#include "duckdb/catalog/catalog.hpp"
#include "duckdb/common/vector/flat_vector.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/parser/parsed_data/create_table_function_info.hpp"
#include "duckdb/function/table_function_input.hpp"
#include "duckdb/parallel/task_scheduler.hpp"
#include "workload.h"
#ifdef DIRECT
#include "layers/physical.hpp"
#endif
using namespace duckdb;

struct Input {
    vector<LogicalType> types;
    vector<Identifier> names;
    std::vector<std::vector<Vector>> blocks;
    size_t count;
    void col(const char *name, LogicalType type, void *base, size_t len, bool nullable=false) {
        names.emplace_back(name);
        types.push_back(type);
        count=len;
        for (size_t i=0; i<len; i+=STANDARD_VECTOR_SIZE) {
            size_t index=i/STANDARD_VECTOR_SIZE;
            if (blocks.size()<=index) blocks.emplace_back();
            size_t n=MinValue<idx_t>(STANDARD_VECTOR_SIZE,len-i);
            blocks[index].emplace_back(type,(data_ptr_t)base+i*8,n);
            if (nullable) {
                for (size_t r=0; r<n; r++) {
                    if (!(mask[(i+r)/64] & (UINT64_C(1)<<((i+r)%64))))
                        FlatVector::SetNull(blocks[index].back(),r,true);
                }
            }
        }
    }
};
static Input fact,dim;
struct Cursor : GlobalTableFunctionState {
    std::atomic<idx_t> pos{0};
    idx_t MaxThreads() const override { return workers; }
};
static unique_ptr<GlobalTableFunctionState> init_scan(ClientContext&,TableFunctionInitInput&) {
    return make_uniq<Cursor>();
}
template<Input &s> static unique_ptr<FunctionData> bind_cols(ClientContext&,TableFunctionBindInput&,
                                                        vector<LogicalType>&types,vector<Identifier>&names) {
    types=s.types;
    names=s.names;
    return make_uniq<TableFunctionData>();
}
template<Input &s> static void scan_cols(ClientContext&,TableFunctionInput &input,DataChunk &out) {
#ifdef DIRECT
    auto i=direct::claim(input,input.global_state->Cast<Cursor>().pos);
#else
    auto i=input.global_state->Cast<Cursor>().pos.fetch_add(1,std::memory_order_relaxed);
#endif
    if (i>=s.blocks.size()) { out.SetChildCardinality(0); return; }
    auto &vec=s.blocks[i];
    for (idx_t c=0; c<vec.size(); c++) out.data[c].Reference(vec[c]);
    out.SetCardinalityUnsafe(vec[0].size());
}
template<Input &s> static void register_source(ClientContext&ctx,const char*name) {
    TableFunction fn(name,{},scan_cols<s>,bind_cols<s>,init_scan);
#ifdef DIRECT
    fn.init_local=direct::local;
#endif
    fn.cardinality=[](ClientContext&,const FunctionData*) {
        return make_uniq<NodeStatistics>(s.count,s.count);
    };
    CreateTableFunctionInfo info(fn);
    Catalog::GetSystemCatalog(ctx).CreateFunction(ctx,info);
}

int main(int argc,char **argv) {
    generate_data(argc,argv);
    fact.col("region_id",LogicalType::BIGINT,shard,rows);
    fact.col("sku_id",LogicalType::BIGINT,item,rows);
    fact.col("price",LogicalType::DOUBLE,price,rows,true);
    if (mode!=SPARSE) {
        dim.col("region_id",LogicalType::BIGINT,dx,dim_rows);
        dim.col("sku_id",LogicalType::BIGINT,dy,dim_rows);
        dim.col("category_id",LogicalType::BIGINT,category,dim_rows);
        dim.col("weight",LogicalType::DOUBLE,weights,dim_rows);
    }
    DBConfig conf;
    conf.SetOptionByName("threads",Value::BIGINT(workers));
    DuckDB db(nullptr,&conf);
    REQUIRE(TaskScheduler::GetScheduler(*db.instance).NumberOfThreads()==(idx_t)workers);
    Connection c(db);
    c.BeginTransaction();
    register_source<fact>(*c.context,"fact_data");
    if (mode!=SPARSE) register_source<dim>(*c.context,"dim_data");
    string sql="SELECT region_id,sku_id,sum(price),count(price),count(*) FROM fact_data() GROUP BY 1,2";
    if (mode!=SPARSE) {
        sql="SELECT region_id,category_id,sum(price*weight),count(price*weight),count(*) "
            "FROM fact_data() JOIN dim_data() USING(region_id,sku_id) ";
        if (mode==FILTERED) sql+="WHERE price>=500 ";
        sql+="GROUP BY 1,2";
    }
    auto stmt=c.Prepare(sql);
    if (stmt->HasError()) { fprintf(stderr,"%s\n",stmt->GetError().c_str()); return 2; }
    auto api=[&]() {
    for (int r=-1; r<3; r++) {
        uint64_t start=nanos();
        auto result=stmt->Execute();
        uint64_t dt=nanos()-start;
        REQUIRE(!result->HasError());
        size_t count=0;
        memset(seen,0,sizeof(seen));
        while (auto chunk=result->Fetch()) {
            if (!chunk->size()) break;
            for (idx_t i=0; i<chunk->size(); i++) {
                auto sum=chunk->GetValue(2,i);
                check_row(chunk->GetValue(0,i).GetValue<int64_t>(),chunk->GetValue(1,i).GetValue<int64_t>(),
                          sum.IsNull()?0:sum.GetValue<double>(),!sum.IsNull(),
                          chunk->GetValue(3,i).GetValue<int64_t>(),chunk->GetValue(4,i).GetValue<int64_t>());
                count++;
            }
        }
        REQUIRE(count==groups && !result->HasError());
        if (r>=0) record(dt,0);
    }

    };
#ifdef DIRECT
    direct::compare(c,*stmt,api);
#else
    api();
#endif
    c.Rollback();
    fact.blocks.clear();
    dim.blocks.clear();
    release_data();
}
