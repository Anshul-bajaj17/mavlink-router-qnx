/* SPDX-FileCopyrightText: 2026 Anshul Bajaj
 * SPDX-License-Identifier: Apache-2.0
 *
 * check.h: a very small test harness. RUN(test) prints the test's name and
 * then "ok", or a line for each CHECK() that failed. finish() prints the
 * totals and gives the program's exit status. A watchdog (alarm()) ends a
 * program that hangs.
 */
#ifndef CHECK_H
#define CHECK_H

#include <stdio.h>
#include <unistd.h>

static int checks, failed;

#define CHECK(cond)                                                     \
    do {                                                                \
        checks++;                                                       \
        if (!(cond)) {                                                  \
            failed++;                                                   \
            printf("  FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

#define RUN(test)                                                       \
    do {                                                                \
        int failed_before = failed;                                     \
        printf("%s\n", #test);                                          \
        fflush(stdout);                                                 \
        test();                                                         \
        if (failed == failed_before)                                    \
            printf("  ok\n");                                           \
    } while (0)

static void start(const char *program)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("%s\n", program);
    alarm(20); /* the watchdog: SIGALRM ends a program that hangs */
}

static int finish(void)
{
    printf("%d checks, %d failed\n", checks, failed);
    return failed == 0 ? 0 : 1;
}

#endif
