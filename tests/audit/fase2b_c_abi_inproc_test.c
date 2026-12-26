#include "yazabase.h"
#include <assert.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <mach/mach.h>
#endif

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static double current_rss_mb(void) {
#if defined(__APPLE__)
    struct mach_task_basic_info info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &count) == KERN_SUCCESS) {
        return (double)info.resident_size / (1024.0 * 1024.0);
    }
#endif
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
#if defined(__APPLE__)
    return (double)ru.ru_maxrss / (1024.0 * 1024.0);
#else
    return (double)ru.ru_maxrss / 1024.0;
#endif
}

typedef struct ReaderCtx {
    yazabase_t *db;
    int tid;
    int iters;
    int64_t checksum;
} ReaderCtx;

static void *reader_thread(void *arg) {
    ReaderCtx *ctx = (ReaderCtx *)arg;
    yazabase_stmt_t *st = NULL;
    int rc = yazabase_prepare(ctx->db, "SELECT id, name, score, note FROM items WHERE id = $1", &st);
    assert(rc == YAZABASE_OK && st != NULL);
    int64_t sum = 0;
    for (int i = 0; i < ctx->iters; i++) {
        int id = ((ctx->tid * 37 + i) % 500) + 1;
        assert(yazabase_reset(st) == YAZABASE_OK);
        assert(yazabase_bind_int64(st, 1, id) == YAZABASE_OK);
        rc = yazabase_step(st);
        assert(rc == YAZABASE_ROW);
        assert(yazabase_column_int64(st, 0) == id);
        if (id % 5 == 0) {
            assert(yazabase_column_is_null(st, 3) == 1);
        } else {
            assert(yazabase_column_is_null(st, 3) == 0);
        }
        sum += yazabase_column_int64(st, 0);
        assert(yazabase_step(st) == YAZABASE_DONE);
    }
    assert(yazabase_finalize(st) == YAZABASE_OK);
    ctx->checksum = sum;
    return NULL;
}

int main(void) {
    char dir_tmpl[] = "/tmp/ydb_inproc_test_XXXXXX";
    char bak_tmpl[] = "/tmp/ydb_inproc_bak_XXXXXX";
    char *db_dir = mkdtemp(dir_tmpl);
    char *bak_dir = mkdtemp(bak_tmpl);
    assert(db_dir != NULL && bak_dir != NULL);

    printf("yazabase_version=%s (%d)\n", yazabase_version(), yazabase_version_number());
    assert(strcmp(yazabase_version(), "1.6.2") == 0);

    yazabase_t *db = NULL;
    int rc = yazabase_open(db_dir, "inproc.ydb", &db);
    if (rc != YAZABASE_OK) {
        fprintf(stderr, "open failed: %d\n", rc);
        return 1;
    }

    rc = yazabase_exec(db, "CREATE TABLE items (id BIGINT PRIMARY KEY, name TEXT, score DOUBLE, note TEXT)", NULL);
    if (rc != YAZABASE_OK) {
        fprintf(stderr, "ddl failed: %s\n", yazabase_errmsg(db));
        return 1;
    }

    assert(yazabase_exec(db, "BEGIN", NULL) == YAZABASE_OK);
    yazabase_stmt_t *ins = NULL;
    assert(yazabase_prepare(db, "INSERT INTO items (id, name, score, note) VALUES ($1, $2, $3, $4)", &ins) == YAZABASE_OK);
    for (int i = 1; i <= 500; i++) {
        char name[32];
        snprintf(name, sizeof(name), "item-%d", i);
        assert(yazabase_reset(ins) == YAZABASE_OK);
        assert(yazabase_bind_int64(ins, 1, i) == YAZABASE_OK);
        assert(yazabase_bind_text(ins, 2, name, -1) == YAZABASE_OK);
        assert(yazabase_bind_double(ins, 3, (double)i * 1.25) == YAZABASE_OK);
        if (i % 5 == 0) {
            assert(yazabase_bind_null(ins, 4) == YAZABASE_OK);
        } else {
            assert(yazabase_bind_text(ins, 4, "ok", 2) == YAZABASE_OK);
        }
        rc = yazabase_step(ins);
        if (rc != YAZABASE_DONE) {
            fprintf(stderr, "insert %d failed: %s\n", i, yazabase_errmsg(db));
            return 1;
        }
    }
    assert(yazabase_finalize(ins) == YAZABASE_OK);
    assert(yazabase_exec(db, "COMMIT", NULL) == YAZABASE_OK);

    yazabase_result_t *res = NULL;
    assert(yazabase_exec(db, "SELECT COUNT(*) FROM items", &res) == YAZABASE_OK);
    assert(yazabase_result_row_count(res) == 1);
    assert(strcmp(yazabase_result_value(res, 0, 0), "500") == 0);
    uint8_t *ybif = NULL;
    size_t ybif_len = 0;
    assert(yazabase_result_encode_ybif(res, &ybif, &ybif_len) == YAZABASE_OK);
    assert(ybif != NULL && ybif_len > 10 && memcmp(ybif, "YBIF\x01\x00", 6) == 0);
    yazabase_free_buffer(ybif);
    yazabase_free_result(res);

    /* Warmup prepared point SELECT */
    yazabase_stmt_t *sel = NULL;
    assert(yazabase_prepare(db, "SELECT id, name, score, note FROM items WHERE id = $1", &sel) == YAZABASE_OK);
    for (int i = 0; i < 100; i++) {
        assert(yazabase_reset(sel) == YAZABASE_OK);
        assert(yazabase_bind_int64(sel, 1, (i % 500) + 1) == YAZABASE_OK);
        assert(yazabase_step(sel) == YAZABASE_ROW);
        assert(yazabase_step(sel) == YAZABASE_DONE);
    }

    double rss_before = current_rss_mb();
    uint64_t t0 = now_ns();
    const int N = 10000;
    int64_t sum_ids = 0;
    for (int i = 0; i < N; i++) {
        int id = (i % 500) + 1;
        assert(yazabase_reset(sel) == YAZABASE_OK);
        assert(yazabase_bind_int64(sel, 1, id) == YAZABASE_OK);
        assert(yazabase_step(sel) == YAZABASE_ROW);
        int64_t got_id = yazabase_column_int64(sel, 0);
        const char *got_name = yazabase_column_text(sel, 1);
        double got_score = yazabase_column_double(sel, 2);
        assert(got_id == id);
        assert(got_name != NULL && strncmp(got_name, "item-", 5) == 0);
        assert(fabs(got_score - (double)id * 1.25) < 1e-9);
        if (id % 5 == 0) {
            assert(yazabase_column_is_null(sel, 3) == 1);
        } else {
            assert(strcmp(yazabase_column_text(sel, 3), "ok") == 0);
        }
        sum_ids += got_id;
        assert(yazabase_step(sel) == YAZABASE_DONE);
    }
    uint64_t t1 = now_ns();
    double rss_after = current_rss_mb();
    assert(yazabase_finalize(sel) == YAZABASE_OK);

    double us_per_op = (double)(t1 - t0) / (1000.0 * (double)N);
    printf("inproc_point_select_10k: %.2f us/op (checksum=%lld, rss=%.2f -> %.2f MiB)\n",
           us_per_op, (long long)sum_ids, rss_before, rss_after);

    /* 4 concurrent C threads sharing yazabase_t* */
    pthread_t th[4];
    ReaderCtx ctx[4];
    for (int t = 0; t < 4; t++) {
        ctx[t].db = db;
        ctx[t].tid = t;
        ctx[t].iters = 250;
        ctx[t].checksum = 0;
        assert(pthread_create(&th[t], NULL, reader_thread, &ctx[t]) == 0);
    }
    for (int t = 0; t < 4; t++) {
        assert(pthread_join(th[t], NULL) == 0);
        assert(ctx[t].checksum > 0);
    }

    assert(yazabase_checkpoint(db) == YAZABASE_OK);
    rc = yazabase_backup(db, bak_dir);
    if (rc != YAZABASE_OK) {
        fprintf(stderr, "backup failed (%d): %s\n", rc, yazabase_errmsg(db));
        return 1;
    }
    assert(yazabase_close(db) == YAZABASE_OK);

    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", db_dir, bak_dir);
    (void)system(cmd);
    printf("fase2b_c_abi_inproc_test: PASS\n");
    return 0;
}
