static int64_t elapsed_ns;
#define SAMPLE_START int64_t t0=now_ns();
#define SAMPLE_END elapsed_ns=now_ns()-t0;
static void sample(run_fn fn) {
    for(int i=-1;i<3;i++) {
        fn(1);
        if(i>=0) printf("%lld\n",(long long)elapsed_ns);
    }
}
