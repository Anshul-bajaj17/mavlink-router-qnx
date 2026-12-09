/* SPDX-FileCopyrightText: 2026 Anshul Bajaj
 * SPDX-License-Identifier: Apache-2.0
 *
 * test_ctl.c: epoll_create1() and epoll_ctl() of the poll() backend.
 */
#include <sys/epoll.h>

#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include "check.h"

static void create_and_close(void)
{
    int ep = epoll_create1(0);
    CHECK(ep >= 0);
    CHECK(close(ep) == 0);

    ep = epoll_create1(EPOLL_CLOEXEC);
    CHECK(ep >= 0);
    CHECK((fcntl(ep, F_GETFD) & FD_CLOEXEC) != 0);
    CHECK(close(ep) == 0);

    errno = 0;
    CHECK(epoll_create1(0x1234) == -1 && errno == EINVAL);
}

static void add_modify_delete(void)
{
    int ep = epoll_create1(0);
    int sv[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    struct epoll_event ev = {.events = EPOLLIN, .data.u32 = 7};

    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, sv[0], &ev) == 0);
    ev.events = EPOLLIN | EPOLLOUT;
    CHECK(epoll_ctl(ep, EPOLL_CTL_MOD, sv[0], &ev) == 0);
    CHECK(epoll_ctl(ep, EPOLL_CTL_DEL, sv[0], NULL) == 0);

    /* Once deleted, it is not in the list any more. */
    errno = 0;
    CHECK(epoll_ctl(ep, EPOLL_CTL_DEL, sv[0], NULL) == -1 && errno == ENOENT);
    errno = 0;
    CHECK(epoll_ctl(ep, EPOLL_CTL_MOD, sv[0], &ev) == -1 && errno == ENOENT);

    close(sv[0]);
    close(sv[1]);
    close(ep);
}

static void level_triggered_only(void)
{
    int ep = epoll_create1(0);
    int sv[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    struct epoll_event ev = {.events = EPOLLIN | EPOLLET};

    errno = 0;
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, sv[0], &ev) == -1 && errno == EINVAL);
    ev.events = EPOLLIN | EPOLLONESHOT;
    errno = 0;
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, sv[0], &ev) == -1 && errno == EINVAL);

    close(sv[0]);
    close(sv[1]);
    close(ep);
}

static void bad_arguments(void)
{
    int ep = epoll_create1(0);
    int sv[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    struct epoll_event ev = {.events = EPOLLIN};

    errno = 0; /* open, but not an epoll instance */
    CHECK(epoll_ctl(sv[1], EPOLL_CTL_ADD, sv[0], &ev) == -1 && errno == EINVAL);
    errno = 0; /* not open at all */
    CHECK(epoll_ctl(998, EPOLL_CTL_ADD, sv[0], &ev) == -1 && errno == EBADF);
    errno = 0; /* not an open descriptor */
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, 999, &ev) == -1 && errno == EBADF);
    errno = 0; /* an instance can't watch itself */
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, ep, &ev) == -1 && errno == EINVAL);
    errno = 0;
    CHECK(epoll_ctl(ep, 42, sv[0], &ev) == -1 && errno == EINVAL);

    close(sv[0]);
    close(sv[1]);
    close(ep);
}

static void a_reused_number_replaces_the_entry(void)
{
    int ep = epoll_create1(0);
    int sv[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    struct epoll_event ev = {.events = EPOLLIN};
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, sv[0], &ev) == 0);

    /* Closed without EPOLL_CTL_DEL; the next socket gets the same number. */
    int old = sv[0];
    close(sv[0]);
    close(sv[1]);
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    CHECK(sv[0] == old);
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, sv[0], &ev) == 0);

    /* One entry: one DEL empties the list. */
    CHECK(epoll_ctl(ep, EPOLL_CTL_DEL, sv[0], NULL) == 0);
    errno = 0;
    CHECK(epoll_ctl(ep, EPOLL_CTL_DEL, sv[0], NULL) == -1 && errno == ENOENT);

    close(sv[0]);
    close(sv[1]);
    close(ep);
}

int main(void)
{
    start("test_ctl");
    RUN(create_and_close);
    RUN(add_modify_delete);
    RUN(level_triggered_only);
    RUN(bad_arguments);
    RUN(a_reused_number_replaces_the_entry);
    return finish();
}
