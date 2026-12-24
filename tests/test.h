/* Tiny test helper: CHECK() reports the failing line and keeps going. */
#ifndef RECO_TEST_H
#define RECO_TEST_H

#include <stdio.h>

static int checks_run, checks_failed;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        checks_run++;                                                                              \
        if (!(cond)) {                                                                             \
            checks_failed++;                                                                       \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);               \
        }                                                                                          \
    } while (0)

#define TEST_RESULT()                                                                              \
    (printf("%s: %d checks, %d failed\n", __FILE__, checks_run, checks_failed), checks_failed != 0)

#endif
