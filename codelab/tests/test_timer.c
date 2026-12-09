/* SPDX-FileCopyrightText: 2026 Anshul Bajaj
 * SPDX-License-Identifier: Apache-2.0
 *
 * test_timer.c: timerfd_create() and timerfd_settime() of the poll() backend,
 * with its epoll_wait().
 */
#include <sys/epoll.h>
#include <sys/timerfd.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "check.h"

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

/* A first expiry in value ms, then one every interval ms (0: once). */
static struct itimerspec ms(long value, long interval)
{
    struct itimerspec its;
    memset(&its, 0, sizeof its);
    its.it_value.tv_sec = value / 1000;
    its.it_value.tv_nsec = value % 1000 * 1000000;
    its.it_interval.tv_sec = interval / 1000;
    its.it_interval.tv_nsec = interval % 1000 * 1000000;
    return its;
}

/* An epoll instance with the timer in its list. */
static int watch(int tfd)
{
    int ep = epoll_create1(0);
    struct epoll_event ev = {.events = EPOLLIN, .data.fd = tfd};
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, tfd, &ev) == 0);
    return ep;
}

static void create(void)
{
    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    CHECK(tfd >= 0);
    CHECK((fcntl(tfd, F_GETFL) & O_NONBLOCK) != 0);
    CHECK((fcntl(tfd, F_GETFD) & FD_CLOEXEC) != 0);
    struct itimerspec before_now = ms(0, 0);
    before_now.it_value.tv_sec = -1;
    errno = 0;
    CHECK(timerfd_settime(tfd, 0, &before_now, NULL) == -1 && errno == EINVAL);
    CHECK(close(tfd) == 0);

    errno = 0;
    CHECK(timerfd_create(12345, 0) == -1 && errno == EINVAL);
    errno = 0;
    CHECK(timerfd_create(CLOCK_MONOTONIC, 0x40) == -1 && errno == EINVAL);
}

static void one_shot_not_early(void)
{
    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK);
    int ep = watch(tfd);
    struct itimerspec in_100ms = ms(100, 0);

    long long before = now_ms();
    CHECK(timerfd_settime(tfd, 0, &in_100ms, NULL) == 0);
    struct epoll_event got;
    CHECK(epoll_wait(ep, &got, 1, -1) == 1);
    CHECK(now_ms() - before >= 100); /* not before it was due */
    CHECK(got.data.fd == tfd && got.events == EPOLLIN);

    uint64_t value = 0;
    CHECK(read(tfd, &value, sizeof value) == (ssize_t)sizeof value);
    CHECK(value == 1);

    /* Once only. */
    CHECK(epoll_wait(ep, &got, 1, 150) == 0);
    close(ep);
    close(tfd);
}

static void periodic(void)
{
    int tfd = timerfd_create(CLOCK_MONOTONIC, 0);
    int ep = watch(tfd);
    struct itimerspec every_20ms = ms(20, 20);
    long long before = now_ms();
    CHECK(timerfd_settime(tfd, 0, &every_20ms, NULL) == 0);

    for (int k = 0; k < 3; k++) {
        struct epoll_event got;
        uint64_t value = 0;
        CHECK(epoll_wait(ep, &got, 1, -1) == 1);
        CHECK(read(tfd, &value, sizeof value) == (ssize_t)sizeof value);
        CHECK(value == 1);
    }
    CHECK(now_ms() - before >= 60); /* the third is due three periods after it was set */
    close(ep);
    close(tfd);
}

static void unread_expiries_read_as_one(void)
{
    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK);
    int ep = watch(tfd);
    struct itimerspec every_10ms = ms(10, 10);
    CHECK(timerfd_settime(tfd, 0, &every_10ms, NULL) == 0);

    /* Waits through several periods without reading. */
    struct epoll_event got;
    for (int k = 0; k < 5; k++) {
        CHECK(epoll_wait(ep, &got, 1, -1) == 1);
        usleep(20000);
    }
    uint64_t value = 0;
    CHECK(read(tfd, &value, sizeof value) == (ssize_t)sizeof value);
    CHECK(value == 1);
    errno = 0;
    CHECK(read(tfd, &value, sizeof value) == -1 && errno == EAGAIN);
    close(ep);
    close(tfd);
}

static void disarm_and_reset(void)
{
    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK);
    int ep = watch(tfd);
    struct itimerspec soon = ms(10, 0), off = ms(0, 0), later = ms(100, 0);
    struct epoll_event got;

    /* Disarmed before it is due: it never fires. */
    CHECK(timerfd_settime(tfd, 0, &soon, NULL) == 0);
    CHECK(timerfd_settime(tfd, 0, &off, NULL) == 0);
    CHECK(epoll_wait(ep, &got, 1, 100) == 0);

    /* Due and not read, then set again: the old expiry is gone. */
    CHECK(timerfd_settime(tfd, 0, &soon, NULL) == 0);
    CHECK(epoll_wait(ep, &got, 1, -1) == 1);
    struct itimerspec old;
    CHECK(timerfd_settime(tfd, 0, &later, &old) == 0);
    CHECK(old.it_interval.tv_sec == 0 && old.it_interval.tv_nsec == 0);
    CHECK(epoll_wait(ep, &got, 1, 0) == 0);
    uint64_t value;
    errno = 0;
    CHECK(read(tfd, &value, sizeof value) == -1 && errno == EAGAIN);

    close(ep);
    close(tfd);
}

static void absolute_time(void)
{
    int tfd = timerfd_create(CLOCK_MONOTONIC, 0);
    int ep = watch(tfd);
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    struct itimerspec at;
    memset(&at, 0, sizeof at);
    at.it_value.tv_sec = now.tv_sec + 1;
    at.it_value.tv_nsec = now.tv_nsec;

    CHECK(timerfd_settime(tfd, TFD_TIMER_ABSTIME, &at, NULL) == 0);
    struct epoll_event got;
    CHECK(epoll_wait(ep, &got, 1, -1) == 1);
    struct timespec then;
    clock_gettime(CLOCK_MONOTONIC, &then);
    CHECK(then.tv_sec > at.it_value.tv_sec
          || (then.tv_sec == at.it_value.tv_sec && then.tv_nsec >= at.it_value.tv_nsec));

    close(ep);
    close(tfd);
}

int main(void)
{
    start("test_timer");
    RUN(create);
    RUN(one_shot_not_early);
    RUN(periodic);
    RUN(unread_expiries_read_as_one);
    RUN(disarm_and_reset);
    RUN(absolute_time);
    return finish();
}
