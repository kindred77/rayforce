#pragma once
#ifdef __cplusplus
extern "C" {
#endif
enum { UNIT=1024, TASK_ROWS=32768, NTHREAD=4 };
void start_pools(void);
void stop_pools(void);
void dispatch(int engine,int size);
void consume(int start,int end);
void duck_start(void);
void duck_stop(void);
void duck_run(int size);
#ifdef __cplusplus
}
#endif
