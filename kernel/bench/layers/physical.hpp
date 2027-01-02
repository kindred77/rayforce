// Run inside a live statement to borrow its plan and executor. The normal
// result collector is installed only after the timed replays have finished.
#include "duckdb/main/client_config.hpp"
#include "duckdb/main/prepared_statement_data.hpp"
#include "duckdb/execution/executor.hpp"
#include "duckdb/execution/operator/helper/physical_result_collector.hpp"
#include "duckdb/common/vector/flat_vector.hpp"
namespace direct {
using namespace duckdb;
struct Range : LocalTableFunctionState { idx_t next=0, end=0; };
static unique_ptr<LocalTableFunctionState> local(ExecutionContext &,TableFunctionInitInput &,GlobalTableFunctionState *) {
    return make_uniq<Range>();
}
static idx_t claim(TableFunctionInput &in, std::atomic<idx_t> &pos) {
    auto &r=in.local_state->Cast<Range>();
    if (r.next==r.end) {
        constexpr idx_t span=32768/STANDARD_VECTOR_SIZE;
        r.next=pos.fetch_add(span,std::memory_order_relaxed);
        r.end=r.next+span;
    }
    return r.next++;
}
#ifdef COMPLEX_CASE
#define ASSERT_ROW REQUIRE
#define CLOCK_NS nanos
#else
#define ASSERT_ROW CHECK
#define CLOCK_NS now_ns
#endif
struct Output final : PhysicalResultCollector {
    mutable idx_t used=0;
    int64_t a[65536], b[65536], valid[65536], count[65536];
    double sum[65536];
    bool ok[65536];
    explicit Output(PreparedStatementData &d):PhysicalResultCollector(*d.physical_plan,d) {}
    unique_ptr<QueryResult> GetResult(GlobalSinkState &) const override { std::abort(); }
    SinkResultType Sink(ExecutionContext &,DataChunk &chunk,OperatorSinkInput &) const override {
        auto &o=*const_cast<Output *>(this);
        auto len=chunk.size();
        ASSERT_ROW(used+len<=65536);
        chunk.Flatten();
        auto copy=[&](auto dst,idx_t c) { memcpy(dst+used,FlatVector::GetData(chunk.data[c]),8*len); };
#ifdef COMPLEX_CASE
        copy(o.a,0); copy(o.b,1); copy(o.sum,2); copy(o.valid,3); copy(o.count,4);
        for(idx_t i=0;i<len;i++) o.ok[used+i]=!FlatVector::IsNull(chunk.data[2],i);
#else
        if(query==GROUP) copy(o.a,0);
        copy(o.sum,query==GROUP);
#endif
        used+=len;
        return SinkResultType::NEED_MORE_INPUT;
    }
    void check() {
#ifdef COMPLEX_CASE
        REQUIRE(used==groups);
        memset(seen,0,sizeof(seen));
        for(idx_t i=0;i<used;i++) check_row(a[i],b[i],sum[i],ok[i],valid[i],count[i]);
#else
        reset_check();
        for(idx_t i=0;i<used;i++) verify_row(query==GROUP?a[i]:0,sum[i]);
        check_end();
#endif
    }
};
#ifndef COMPLEX_CASE
static void group_only(ClientContext &,PreparedStatementData &);
#endif
static void replay(Connection &c,PreparedStatement &stmt) {
    int calls=0;
    ClientConfig::GetConfig(*c.context).get_result_collector=[&](ClientContext &ctx,PreparedStatementData &data) {
        ASSERT_ROW(++calls==1);
#ifndef COMPLEX_CASE
        if(getenv("OPERATOR")) {
            group_only(ctx,data);
            return PhysicalResultCollector::GetResultCollector(ctx,data);
        }
#endif
        auto &ex=ctx.GetExecutor();
        auto out=make_uniq<Output>(data);
        if(getenv("PLAN")) fprintf(stderr,"%s\n",out->plan.ToString().c_str());
        for(int i=-1;i<3;i++) {
            out->used=0;
            auto start=CLOCK_NS();
            ex.Initialize(*out);
            while(true) {
                auto state=ex.ExecuteTask();
                if(state==QueryResultState::FINISHED) break;
                if(state==QueryResultState::BLOCKED || state==QueryResultState::NO_TASKS_AVAILABLE)
                    ex.WaitForTask();
                else ASSERT_ROW(state==QueryResultState::NOT_READY);
            }
            auto elapsed=CLOCK_NS()-start;
            out->check();
            if(i>=0) printf("%llu\n",(unsigned long long)elapsed);
            ex.Reset();
        }
        return PhysicalResultCollector::GetResultCollector(ctx,data);
    };
    auto r=stmt.Execute();
    if(r->HasError()) { fprintf(stderr,"%s\n",r->GetError().c_str()); exit(2); }
    ASSERT_ROW(calls==1);
    ClientConfig::GetConfig(*c.context).get_result_collector=nullptr;
}
}

// Keep both paths on the same statement, source allocations and pool.
// Each block includes its own discarded, verified warmup.
namespace direct {
template<class T> static void compare(Connection &c,PreparedStatement &stmt,T api) {
    const char *pair=getenv("PAIR");
    if(pair && atoi(pair)) api();
    if(pair || !getenv("L3")) replay(c,stmt);
    if((pair && !atoi(pair)) || (!pair && getenv("L3"))) api();
}
}
