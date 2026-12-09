/* SPDX-FileCopyrightText: 2026 Anshul Bajaj
 * SPDX-License-Identifier: Apache-2.0
 *
 * sys/epoll.h of the poll() backend: the epoll calls, types and constants
 * that beat.c, the backend and its tests use, provided by
 * platform/poll/epoll_timerfd.c.
 * Level-triggered only. The functions are renamed, so that they never clash
 * with a C library's own epoll.
 */
#ifndef PLATFORM_POLL_SYS_EPOLL_H
#define PLATFORM_POLL_SYS_EPOLL_H

#include <fcntl.h>
#include <stdint.h>

#define EPOLL_CLOEXEC O_CLOEXEC

#define EPOLLIN      0x001
#define EPOLLPRI     0x002
#define EPOLLOUT     0x004
#define EPOLLERR     0x008
#define EPOLLHUP     0x010
#define EPOLLONESHOT (1U << 30)
#define EPOLLET      (1U << 31)

#define EPOLL_CTL_ADD 1
#define EPOLL_CTL_DEL 2
#define EPOLL_CTL_MOD 3

typedef union epoll_data {
    void *ptr;
    int fd;
    uint32_t u32;
    uint64_t u64;
} epoll_data_t;

struct epoll_event {
    uint32_t events;
    epoll_data_t data;
};

#define epoll_create1 poll_epoll_create1
#define epoll_ctl     poll_epoll_ctl
#define epoll_wait    poll_epoll_wait

int epoll_create1(int flags);
int epoll_ctl(int epfd, int op, int fd, struct epoll_event *event);
int epoll_wait(int epfd, struct epoll_event *events, int maxevents, int timeout);

#endif
