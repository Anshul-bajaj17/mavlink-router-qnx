/* SPDX-FileCopyrightText: 2026 Anshul Bajaj
 * SPDX-License-Identifier: Apache-2.0
 *
 * beat.c: a small event loop, written for Linux's epoll and timerfd. It has
 * one UDP socket and one periodic timer in its loop. At each tick of the
 * timer it sends a numbered beat to its own socket, and it prints each beat
 * that arrives there.
 *
 *   beat [count]
 *
 * It stops once count beats have arrived (with no count, never), or at
 * SIGINT or SIGTERM.
 */
#include <sys/epoll.h>
#include <sys/timerfd.h>

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static volatile sig_atomic_t stop;

static void on_signal(int sig)
{
    stop = sig;
}

static int fail(const char *what)
{
    fprintf(stderr, "beat: %s: %s\n", what, strerror(errno));
    return 1;
}

int main(int argc, char *argv[])
{
    int count = argc > 1 ? atoi(argv[1]) : 0;
    int sent = 0, received = 0;

    /* The handler only sets stop. When a signal ends the wait, epoll_wait()
     * returns -1 with EINTR, and the loop looks at stop. */
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    /* A UDP socket on a free port of 127.0.0.1, connected to itself. */
    struct sockaddr_in addr;
    socklen_t len = sizeof addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0 || bind(sock, (struct sockaddr *)&addr, sizeof addr) < 0
        || getsockname(sock, (struct sockaddr *)&addr, &len) < 0
        || connect(sock, (struct sockaddr *)&addr, sizeof addr) < 0)
        return fail("socket");

    /* A timer that is due once a second, from a second from now. */
    struct itimerspec every_second;
    memset(&every_second, 0, sizeof every_second);
    every_second.it_value.tv_sec = 1;
    every_second.it_interval.tv_sec = 1;
    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (tfd < 0 || timerfd_settime(tfd, 0, &every_second, NULL) < 0)
        return fail("timer");

    /* Both in one epoll instance, each known by its descriptor. */
    int ep = epoll_create1(EPOLL_CLOEXEC);
    struct epoll_event ev = {.events = EPOLLIN, .data.fd = sock};
    if (ep < 0 || epoll_ctl(ep, EPOLL_CTL_ADD, sock, &ev) < 0)
        return fail("epoll");
    ev.data.fd = tfd;
    if (epoll_ctl(ep, EPOLL_CTL_ADD, tfd, &ev) < 0)
        return fail("epoll");

    while (!stop && (count == 0 || received < count)) {
        struct epoll_event events[8];
        int n = epoll_wait(ep, events, 8, -1);
        if (n < 0) {
            if (errno == EINTR)
                continue; /* a signal: the loop's condition looks at stop */
            return fail("epoll_wait");
        }
        for (int i = 0; i < n; i++) {
            if (events[i].data.fd == tfd) {
                uint64_t ticks;
                if (read(tfd, &ticks, sizeof ticks) != (ssize_t)sizeof ticks)
                    continue;
                if (count == 0 || sent < count) {
                    char beat[32];
                    int size = snprintf(beat, sizeof beat, "beat %d", ++sent);
                    send(sock, beat, size, 0);
                }
            } else if (events[i].data.fd == sock) {
                char beat[32];
                ssize_t size = recv(sock, beat, sizeof beat - 1, 0);
                if (size < 0)
                    continue;
                beat[size] = '\0';
                printf("received \"%s\"\n", beat);
                received++;
            }
        }
    }

    if (stop)
        printf("stopped by %s\n", stop == SIGINT ? "SIGINT" : "SIGTERM");
    printf("%d sent, %d received\n", sent, received);
    close(ep);
    close(tfd);
    close(sock);
    return 0;
}
