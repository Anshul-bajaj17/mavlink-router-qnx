/* SPDX-FileCopyrightText: 2026 Anshul Bajaj
 * SPDX-License-Identifier: Apache-2.0
 *
 * sys/timerfd.h of the poll() backend: the timerfd calls and constants that
 * beat.c, the backend and its tests use, provided by
 * platform/poll/epoll_timerfd.c. A timer's expiries are written to it from
 * inside epoll_wait(), so it becomes readable only while a thread waits
 * there, and read() returns 1, not the number of expiries. The functions
 * are renamed, so that they never clash with a C library's own timerfd.
 */
#ifndef PLATFORM_POLL_SYS_TIMERFD_H
#define PLATFORM_POLL_SYS_TIMERFD_H

#include <fcntl.h>
#include <time.h>

#define TFD_NONBLOCK      O_NONBLOCK
#define TFD_CLOEXEC       O_CLOEXEC
#define TFD_TIMER_ABSTIME 1

#define timerfd_create  poll_timerfd_create
#define timerfd_settime poll_timerfd_settime

int timerfd_create(int clockid, int flags);
int timerfd_settime(int fd, int flags, const struct itimerspec *new_value,
                    struct itimerspec *old_value);

#endif
