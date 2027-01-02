#include "duckdb.hpp"
#include "duckdb/catalog/catalog.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/parser/parsed_data/create_table_function_info.hpp"
#include "duckdb/function/table_function_input.hpp"
#include "duckdb/parallel/task_scheduler.hpp"
#include "duckdb/storage/statistics/base_statistics.hpp"
#include "duckdb/storage/statistics/numeric_stats.hpp"
#include "olap.h"
#ifdef DIRECT
#include "layers/physical.hpp"
#endif
using namespace duckdb;
struct Source {
 vector<LogicalType> types;
 vector<Identifier> names;
 std::vector<std::vector<Vector>> blocks;
 void col(const char* name,LogicalType type,void *base,int len){
  names.emplace_back(name);types.push_back(type);
  for(int i=0;i<len;i+=STANDARD_VECTOR_SIZE){
   idx_t bi=i/STANDARD_VECTOR_SIZE;
   if(blocks.size()<=bi)blocks.emplace_back();
   blocks[bi].emplace_back(type,(data_ptr_t)base+i*8,MinValue<idx_t>(STANDARD_VECTOR_SIZE,len-i));
  }
 }
};
static Source fact,dim;
#ifdef DIRECT
#include "layers/group.hpp"
#endif
struct Cursor:GlobalTableFunctionState{
 std::atomic<idx_t> pos{0};
 idx_t MaxThreads() const override {return threads;}
};
static unique_ptr<GlobalTableFunctionState> init(ClientContext&,TableFunctionInitInput&){return make_uniq<Cursor>();}
template<Source &s>static unique_ptr<FunctionData> bind_cols(ClientContext&,TableFunctionBindInput&,vector<LogicalType>&types,vector<Identifier>&names){
 types=s.types;names=s.names;return make_uniq<TableFunctionData>();
}
template<Source &s>static void scan_cols(ClientContext&,TableFunctionInput &input,DataChunk &out){
#ifdef DIRECT
    auto i=direct::claim(input,input.global_state->Cast<Cursor>().pos);
#else
    auto i=input.global_state->Cast<Cursor>().pos.fetch_add(1,std::memory_order_relaxed);
#endif
 if(i>=s.blocks.size()){out.SetChildCardinality(0);return;}
 auto &vec=s.blocks[i];
 for(idx_t c=0;c<vec.size();c++)out.data[c].Reference(vec[c]);
 out.SetCardinalityUnsafe(vec[0].size());
}
template<Source &s>static void register_source(ClientContext&ctx,const char*name){
 TableFunction fn(name,{},scan_cols<s>,bind_cols<s>,init);
#ifdef DIRECT
    fn.init_local=direct::local;
#endif
 fn.cardinality=[](ClientContext&,const FunctionData*) {
  idx_t rows=&s==&fact?n:k;
  return make_uniq<NodeStatistics>(rows,rows);
 };
 if(!getenv("NO_KEY_STATS")&&(query==GROUP||query==JOIN)){
  fn.statistics=[](ClientContext&,const FunctionData*,column_t c)->unique_ptr<BaseStatistics>{
   if(c!=0)return nullptr;
   auto stats=BaseStatistics::CreateEmpty(LogicalType::BIGINT);
   stats.SetHasNoNull();
   NumericStats::SetMin(stats,Value::BIGINT(0));
   NumericStats::SetMax(stats,Value::BIGINT(k-1));
   return make_uniq<BaseStatistics>(std::move(stats));
  };
 }
 CreateTableFunctionInfo info(fn);Catalog::GetSystemCatalog(ctx).CreateFunction(ctx,info);
}
static PreparedStatement* plan;
#ifdef DIRECT
#include "layers/sample.h"
#endif
static void run(int verify){

#ifdef DIRECT
 SAMPLE_START
#endif
 auto r=plan->Execute();

#ifdef DIRECT
 SAMPLE_END
#endif
 if(r->HasError()){fprintf(stderr,"%s\n",r->GetError().c_str());exit(2);}
 if(verify){
  reset_check();
  while(auto chunk=r->Fetch()){
   if(!chunk->size())break;
   for(idx_t i=0;i<chunk->size();i++)
    verify_row(query==GROUP?chunk->GetValue(0,i).GetValue<int64_t>():0,chunk->GetValue(query==GROUP?1:0,i).GetValue<double>());
  }
  CHECK(!r->HasError());check_end();
 }
}
int main(int argc,char**argv){
 generate(argc,argv);
 if(query==GROUP||query==JOIN)fact.col("id",LogicalType::BIGINT,key,n);
 if(query!=JOIN)fact.col("price",LogicalType::DOUBLE,price,n);
 if(query==FILTER||query==REDUCE)fact.col("disc",LogicalType::DOUBLE,disc,n);
 if(query==FILTER)fact.col("daynum",LogicalType::BIGINT,day,n);
 if(query==JOIN){dim.col("id",LogicalType::BIGINT,dimkey,k);dim.col("wt",LogicalType::DOUBLE,weight,k);}
 DBConfig conf;conf.SetOptionByName("threads",Value::BIGINT(threads));
 DuckDB db(nullptr,&conf);Connection c(db);
#ifdef DIRECT
 if(getenv("PERFECT") || getenv("OPERATOR")) {
  auto setting=c.Query("SET perfect_ht_threshold=18");
  CHECK(!setting->HasError());
 }
#endif
 c.BeginTransaction();
 CHECK(TaskScheduler::GetScheduler(*db.instance).NumberOfThreads()==(idx_t)threads);
 register_source<fact>(*c.context,"fact_data");
 if(query==JOIN)register_source<dim>(*c.context,"dim_data");
 const char*sql[]={"SELECT sum(price*disc) FROM fact_data() WHERE daynum>=365 AND daynum<730 AND disc>=5 AND disc<8",
 "SELECT id,sum(price) FROM fact_data() GROUP BY id",
 "SELECT sum(wt) FROM fact_data() JOIN dim_data() USING(id)",
 "SELECT sum(price*disc) FROM fact_data()"};
 auto stmt=c.Prepare(sql[query]);if(stmt->HasError()){fprintf(stderr,"%s\n",stmt->GetError().c_str());return 2;}
#ifdef DIRECT
 if (getenv("L3")) { plan=stmt.get(); sample(run); }
 else direct::replay(c,*stmt);
#else
 plan=stmt.get();measure(run);
#endif
 c.Rollback();fact.blocks.clear();dim.blocks.clear();
}
