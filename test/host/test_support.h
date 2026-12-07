#pragma once

#include <stdio.h>

static int g_failures;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

#define CHECK_EQ_INT(actual, expected)                                                   \
    do {                                                                                 \
        long long a_ = (long long)(actual);                                              \
        long long e_ = (long long)(expected);                                            \
        if (a_ != e_) {                                                                  \
            fprintf(stderr, "%s:%d: %s = %lld, expected %lld\n", __FILE__, __LINE__, #actual, \
                    a_, e_);                                                             \
            ++g_failures;                                                                \
        }                                                                                \
    } while (0)

#define RUN(test)                  \
    do {                           \
        int before_ = g_failures;  \
        test();                    \
        printf("%s %s\n", g_failures == before_ ? "ok  " : "FAIL", #test); \
    } while (0)
