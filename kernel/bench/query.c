#define _GNU_SOURCE
#include "../vk.h"
#include "olap.h"

static vk_pool *pool;
static vk_filter predicate;

#ifdef DIRECT
#include "layers/sample.h"
#endif
static void run(int verify) {

#ifdef DIRECT
 SAMPLE_START
#endif
 double sum = 0, *sums = NULL;
    int64_t *ids = NULL;
    size_t used = 0;
    switch (query) {
    case FILTER:
    case REDUCE:
        CHECK(!vk_dot(pool, n, price, disc, query == FILTER ? &predicate : NULL, &sum));
        break;
    case JOIN:
        CHECK(!vk_join_sum(pool, n, key, k, dimkey, weight, k, &sum));
        break;
    case GROUP:
        ids = malloc(k * sizeof(*ids));
        sums = malloc(k * sizeof(*sums));
        CHECK(ids && sums && !vk_group_sum(pool, n, key, price, k, ids, sums, &used));
        break;
    }

#ifdef DIRECT
 SAMPLE_END
#endif
 if (verify) {
        reset_check();
        if (query == GROUP) {
            for (size_t j = 0; j < used; j++) verify_row(ids[j], sums[j]);
        } else verify_row(0, sum);
        check_end();
    }
    free(ids);
    free(sums);
}

int main(int argc, char **argv) {
    generate(argc, argv);
    predicate = (vk_filter){day, disc, 365, 730, 5, 8};
    pool = vk_create(threads);
    CHECK(pool);

#ifdef DIRECT
 sample(run);
#else
 measure(run);
#endif

    vk_destroy(pool);
    free(key); free(day); free(price); free(disc); free(dimkey);
    free(weight); free(oracle); free(visited);
}
