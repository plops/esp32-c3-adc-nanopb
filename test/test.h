#pragma once
/// Minimal test harness — no dependencies beyond the standard library.

#include <cstdio>
#include <cstdlib>
#include <cmath>

static int g_tests_run = 0;
static int g_tests_failed = 0;

#define ASSERT_TRUE(expr) do { \
    g_tests_run++; \
    if (!(expr)) { \
        std::fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        g_tests_failed++; \
    } \
} while(0)

#define ASSERT_EQ(a, b) do { \
    g_tests_run++; \
    if ((a) != (b)) { \
        std::fprintf(stderr, "  FAIL %s:%d: %s != %s\n", __FILE__, __LINE__, #a, #b); \
        g_tests_failed++; \
    } \
} while(0)

#define ASSERT_NEAR(a, b, tol) do { \
    g_tests_run++; \
    if (std::fabs((double)(a) - (double)(b)) > (tol)) { \
        std::fprintf(stderr, "  FAIL %s:%d: |%s - %s| > %s  (%.6f vs %.6f)\n", \
            __FILE__, __LINE__, #a, #b, #tol, (double)(a), (double)(b)); \
        g_tests_failed++; \
    } \
} while(0)

#define RUN_TEST(fn) do { \
    std::printf("  %s ... ", #fn); \
    fn(); \
    std::printf("ok\n"); \
} while(0)

#define TEST_REPORT() do { \
    std::printf("\n%d tests, %d failed\n", g_tests_run, g_tests_failed); \
    return g_tests_failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE; \
} while(0)
