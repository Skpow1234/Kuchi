/* Tiny self-contained assert helper for Kuchi's tests (no external framework). */
#ifndef KUCHI_TEST_H
#define KUCHI_TEST_H

#include <stdio.h>

static int kt_checks = 0;
static int kt_failures = 0;

#define KT_CHECK(cond) \
    do { \
        kt_checks++; \
        if (!(cond)) { \
            kt_failures++; \
            fprintf(stderr, "%s:%d: CHECK FAILED: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

#define KT_CHECK_EQ(actual, expected) \
    do { \
        long long kt_a = (long long)(actual); \
        long long kt_e = (long long)(expected); \
        kt_checks++; \
        if (kt_a != kt_e) { \
            kt_failures++; \
            fprintf(stderr, "%s:%d: CHECK FAILED: %s == %s (got %lld, expected %lld)\n", \
                    __FILE__, __LINE__, #actual, #expected, kt_a, kt_e); \
        } \
    } while (0)

/* Returns the process exit code: 0 when every check passed. */
static int kt_finish(const char *name)
{
    if (kt_failures != 0) {
        fprintf(stderr, "%s: %d of %d checks FAILED\n", name, kt_failures, kt_checks);
        return 1;
    }
    printf("%s: all %d checks passed\n", name, kt_checks);
    return 0;
}

#endif /* KUCHI_TEST_H */
