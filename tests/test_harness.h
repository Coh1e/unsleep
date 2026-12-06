#ifndef UNSLEEP_TEST_HARNESS_H
#define UNSLEEP_TEST_HARNESS_H

/* Minimal test harness: one counter pair, two check macros and a report.
 *
 * Deliberately no test framework and no variadic macros, so the tests stay C89
 * (SPEC.md section 7, items 9 and 12). Each test file is its own executable and
 * CTest runs it as one suite.
 */

#include <stdio.h>

static int u_checks = 0;
static int u_failures = 0;

static void u_check(int passed, const char *what, const char *file, int line)
{
    u_checks++;
    if (!passed) {
        u_failures++;
        printf("FAIL %s:%d: %s\n", file, line, what);
    }
}

/* Reports the expression that failed; no message needed. */
#define CHECK(condition) u_check((condition) ? 1 : 0, #condition, __FILE__, __LINE__)

/* Reports a literal explanation plus the expression. */
#define CHECK_MSG(condition, message) \
    u_check((condition) ? 1 : 0, message " [" #condition "]", __FILE__, __LINE__)

static int u_report(const char *suite)
{
    printf("%s: %d checks, %d failures\n", suite, u_checks, u_failures);
    return u_failures == 0 ? 0 : 1;
}

#endif /* UNSLEEP_TEST_HARNESS_H */
