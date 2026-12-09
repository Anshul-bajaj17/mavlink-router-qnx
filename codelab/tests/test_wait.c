/* SPDX-FileCopyrightText: 2026 Anshul Bajaj
 * SPDX-License-Identifier: Apache-2.0
 *
 * test_wait.c: epoll_wait() of the poll() backend.
 */
#include <sys/epoll.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "check.h"

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static void nothing_ready(void)
{
    int ep = epoll_create1(0);
    int sv[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    struct epoll_event ev = {.events = EPOLLIN}, got;
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, sv[0], &ev) == 0);

    CHECK(epoll_wait(ep, &got, 1, 0) == 0);
    long long before = now_ms();
    CHECK(epoll_wait(ep, &got, 1, 50) == 0);
    CHECK(now_ms() - before >= 50); /* it waited the whole timeout */

    close(sv[0]);
    close(sv[1]);
    close(ep);
}

static void readable_and_level_triggered(void)
{
    int ep = epoll_create1(0);
    int sv[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    struct epoll_event ev = {.events = EPOLLIN, .data.u64 = 0x1122334455667788ULL}, got;
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, sv[0], &ev) == 0);
    CHECK(write(sv[1], "x", 1) == 1);

    memset(&got, 0, sizeof got);
    CHECK(epoll_wait(ep, &got, 1, -1) == 1);
    CHECK(got.events == EPOLLIN);
    CHECK(got.data.u64 == 0x1122334455667788ULL);

    /* Not read yet: reported again. Read: not reported. */
    CHECK(epoll_wait(ep, &got, 1, 0) == 1);
    char c;
    CHECK(read(sv[0], &c, 1) == 1);
    CHECK(epoll_wait(ep, &got, 1, 0) == 0);

    close(sv[0]);
    close(sv[1]);
    close(ep);
}

static void writable_when_asked(void)
{
    int ep = epoll_create1(0);
    int sv[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    struct epoll_event ev = {.events = EPOLLOUT}, got;
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, sv[0], &ev) == 0);

    CHECK(epoll_wait(ep, &got, 1, 0) == 1);
    CHECK(got.events == EPOLLOUT);

    /* Asked for EPOLLIN only, and nothing to read: nothing to report. */
    ev.events = EPOLLIN;
    CHECK(epoll_ctl(ep, EPOLL_CTL_MOD, sv[0], &ev) == 0);
    CHECK(epoll_wait(ep, &got, 1, 0) == 0);

    close(sv[0]);
    close(sv[1]);
    close(ep);
}

static void deleted_is_not_reported(void)
{
    int ep = epoll_create1(0);
    int sv[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    struct epoll_event ev = {.events = EPOLLIN}, got;
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, sv[0], &ev) == 0);
    CHECK(write(sv[1], "x", 1) == 1);
    CHECK(epoll_wait(ep, &got, 1, 0) == 1);

    CHECK(epoll_ctl(ep, EPOLL_CTL_DEL, sv[0], NULL) == 0);
    CHECK(epoll_wait(ep, &got, 1, 0) == 0);

    close(sv[0]);
    close(sv[1]);
    close(ep);
}

static void hang_up_reaches_the_reader(void)
{
    int ep = epoll_create1(0);
    int fds[2];
    CHECK(pipe(fds) == 0);
    struct epoll_event ev = {.events = EPOLLIN}, got;
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, fds[0], &ev) == 0);
    close(fds[1]); /* the writer goes */

    CHECK(epoll_wait(ep, &got, 1, 0) == 1);
    CHECK(got.events & EPOLLIN);
    char c;
    CHECK(read(fds[0], &c, 1) == 0); /* end of file */

    close(fds[0]);
    close(ep);
}

static void closed_without_delete_leaves_the_list(void)
{
    int ep = epoll_create1(0);
    int sv[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    struct epoll_event ev = {.events = EPOLLIN}, got;
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, sv[0], &ev) == 0);
    int old = sv[0];
    close(sv[0]);
    close(sv[1]);

    CHECK(epoll_wait(ep, &got, 1, 0) == 0);

    /* A new socket gets the old number: the list must not know it. */
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    CHECK(sv[0] == old);
    errno = 0;
    CHECK(epoll_ctl(ep, EPOLL_CTL_DEL, sv[0], NULL) == -1 && errno == ENOENT);

    close(sv[0]);
    close(sv[1]);
    close(ep);
}

static void maxevents_takes_turns(void)
{
    int ep = epoll_create1(0);
    int sv[3][2];
    for (int i = 0; i < 3; i++) {
        CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv[i]) == 0);
        struct epoll_event ev = {.events = EPOLLIN, .data.u32 = i};
        CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, sv[i][0], &ev) == 0);
        CHECK(write(sv[i][1], "x", 1) == 1);
    }

    /* All three stay ready; one at a time, each gets its turn. */
    int seen[3] = {0, 0, 0};
    for (int k = 0; k < 3; k++) {
        struct epoll_event got;
        CHECK(epoll_wait(ep, &got, 1, 0) == 1);
        if (got.data.u32 < 3)
            seen[got.data.u32]++;
    }
    CHECK(seen[0] == 1 && seen[1] == 1 && seen[2] == 1);

    struct epoll_event all[8];
    CHECK(epoll_wait(ep, all, 8, 0) == 3);

    for (int i = 0; i < 3; i++) {
        close(sv[i][0]);
        close(sv[i][1]);
    }
    close(ep);
}

#define MANY 150

static void many_descriptors(void)
{
    int ep = epoll_create1(0);
    static int sv[MANY][2];
    int added = 0;
    for (int i = 0; i < MANY; i++) {
        struct epoll_event ev = {.events = EPOLLIN, .data.u32 = i};
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv[i]) == 0
            && epoll_ctl(ep, EPOLL_CTL_ADD, sv[i][0], &ev) == 0 && write(sv[i][1], "x", 1) == 1)
            added++;
    }
    CHECK(added == MANY);

    static struct epoll_event got[MANY + 1];
    CHECK(epoll_wait(ep, got, MANY + 1, 0) == MANY);

    for (int i = 0; i < MANY; i++) {
        close(sv[i][0]);
        close(sv[i][1]);
    }
    close(ep);
}

static volatile sig_atomic_t signalled;

static void on_usr1(int sig)
{
    (void)sig;
    signalled = 1;
}

static void a_signal_ends_the_wait(void)
{
    /* As in beat.c, the handler only notes the signal. */
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_usr1;
    sigaction(SIGUSR1, &sa, NULL);

    int ep = epoll_create1(0);
    int sv[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    struct epoll_event ev = {.events = EPOLLIN}, got;
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, sv[0], &ev) == 0);

    /* A child sends us SIGUSR1 again and again while we wait; nothing else
     * will come. The first signal that lands in the wait must end it. */
    pid_t parent = getpid();
    pid_t child = fork();
    if (child < 0) {
        CHECK(child >= 0);
        close(sv[0]);
        close(sv[1]);
        close(ep);
        return;
    }
    if (child == 0) {
        for (int i = 0; i < 100 && getppid() == parent; i++) {
            usleep(100000);
            kill(parent, SIGUSR1);
        }
        _exit(0);
    }
    errno = 0;
    int n = epoll_wait(ep, &got, 1, -1);
    int e = errno;
    kill(child, SIGKILL);
    while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {
    }
    CHECK(n == -1 && e == EINTR);
    CHECK(signalled);

    close(sv[0]);
    close(sv[1]);
    close(ep);
}

int main(void)
{
    start("test_wait");
    RUN(nothing_ready);
    RUN(readable_and_level_triggered);
    RUN(writable_when_asked);
    RUN(deleted_is_not_reported);
    RUN(hang_up_reaches_the_reader);
    RUN(closed_without_delete_leaves_the_list);
    RUN(maxevents_takes_turns);
    RUN(many_descriptors);
    RUN(a_signal_ends_the_wait);
    return finish();
}
