#include "dispatch.h"
#include "duckdb.hpp"
#include "duckdb/parallel/task_executor.hpp"
using namespace duckdb;
static DuckDB *db;
void duck_start() {
    DBConfig config;
    config.SetOptionByName("threads",Value::BIGINT(NTHREAD));
    db=new DuckDB(nullptr,&config);
    if(TaskScheduler::GetScheduler(*db->instance).NumberOfThreads()!=NTHREAD) abort();
}
void duck_stop() { delete db; }
struct RangeTask final : BaseExecutorTask {
    int start,end;
    RangeTask(TaskExecutor &e,int s,int t):BaseExecutorTask(e),start(s),end(t) {}
    void ExecuteTask() override {
        for(int i=start;i<end;i+=UNIT) consume(i,std::min(i+UNIT,end));
    }
};
void duck_run(int size) {
    TaskExecutor exec(TaskScheduler::GetScheduler(*db->instance));
    vector<unique_ptr<BaseExecutorTask>> jobs;
    jobs.reserve((size+TASK_ROWS-1)/TASK_ROWS);
    for(int i=0;i<size;i+=TASK_ROWS)
        jobs.emplace_back(make_uniq<RangeTask>(exec,i,std::min(i+TASK_ROWS,size)));
    exec.ScheduleTasks(std::move(jobs));
    exec.WorkOnTasks();
}
