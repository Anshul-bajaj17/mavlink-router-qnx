/* SPDX-FileCopyrightText: 2026 Anshul Bajaj
 * SPDX-License-Identifier: Apache-2.0
 *
 * epoll_timerfd.c: epoll and timerfd on poll(), for a program written for
 * Linux's epoll and timerfd. One thread only: nothing here takes a lock.
 */
#include <sys/epoll.h>
#include <sys/timerfd.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/* An epoll instance is an open /dev/null, so that close() works on it, and
 * an interest list kept here, in the process. */
struct interest {
    int fd;
    uint32_t events;
    epoll_data_t data;
};

struct instance {
    int epfd;
    struct interest *list;
    int count, size;
    int next; /* where epoll_wait() starts looking next time */
};

static struct instance *instances;
static int n_instances;

static struct instance *find_instance(int epfd)
{
    for (int i = 0; i < n_instances; i++)
        if (instances[i].epfd == epfd)
            return &instances[i];
    return NULL;
}

static int find_fd(const struct instance *in, int fd)
{
    for (int i = 0; i < in->count; i++)
        if (in->list[i].fd == fd)
            return i;
    return -1;
}

int epoll_create1(int flags)
{
    if (flags & ~EPOLL_CLOEXEC) {
        errno = EINVAL;
        return -1;
    }
    int fd = open("/dev/null", O_RDONLY | (flags & EPOLL_CLOEXEC ? O_CLOEXEC : 0));
    if (fd < 0)
        return -1;

    /* An instance listed under this number was closed: start it afresh. */
    struct instance *in = find_instance(fd);
    if (in != NULL) {
        free(in->list);
    } else {
        struct instance *more = realloc(instances, (n_instances + 1) * sizeof *more);
        if (more == NULL) {
            close(fd);
            errno = ENOMEM;
            return -1;
        }
        instances = more;
        in = &instances[n_instances++];
    }
    *in = (struct instance){.epfd = fd};
    return fd;
}

int epoll_ctl(int epfd, int op, int fd, struct epoll_event *event)
{
    struct instance *in = find_instance(epfd);
    if ((in == NULL && fcntl(epfd, F_GETFD) < 0) || fd < 0 || fcntl(fd, F_GETFD) < 0) {
        errno = EBADF; /* epfd or fd is not open */
        return -1;
    }
    if (in == NULL || fd == epfd) {
        errno = EINVAL; /* not an instance, or an instance watching itself */
        return -1;
    }
    if (op == EPOLL_CTL_ADD || op == EPOLL_CTL_MOD) {
        if (event == NULL) {
            errno = EFAULT;
            return -1;
        }
        if (event->events & (EPOLLET | EPOLLONESHOT)) {
            errno = EINVAL; /* level-triggered only */
            return -1;
        }
    }

    int i = find_fd(in, fd);
    switch (op) {
    case EPOLL_CTL_ADD:
        /* Still listed: closed without EPOLL_CTL_DEL, and the number used
         * again. epoll forgets a descriptor when it is closed, so replace it. */
        if (i < 0) {
            if (in->count == in->size) {
                int size = in->size ? 2 * in->size : 8;
                struct interest *more = realloc(in->list, size * sizeof *more);
                if (more == NULL) {
                    errno = ENOMEM;
                    return -1;
                }
                in->list = more;
                in->size = size;
            }
            i = in->count++;
            in->list[i].fd = fd;
        }
        in->list[i].events = event->events;
        in->list[i].data = event->data;
        return 0;
    case EPOLL_CTL_MOD:
        if (i < 0) {
            errno = ENOENT;
            return -1;
        }
        in->list[i].events = event->events;
        in->list[i].data = event->data;
        return 0;
    case EPOLL_CTL_DEL:
        if (i < 0) {
            errno = ENOENT;
            return -1;
        }
        in->list[i] = in->list[--in->count]; /* the last one takes its place */
        return 0;
    }
    errno = EINVAL;
    return -1;
}

/* Helpers for epoll_wait() and the timers. */
#define NS_PER_MS  1000000ULL
#define NS_PER_SEC 1000000000ULL

static uint64_t now_ns(clockid_t clock)
{
    struct timespec ts;
    clock_gettime(clock, &ts);
    return (uint64_t)ts.tv_sec * NS_PER_SEC + (uint64_t)ts.tv_nsec;
}

/* What is left of a timeout in milliseconds that began at start: -1 stays
 * -1 (wait for ever). */
static int time_left(uint64_t start, int timeout)
{
    if (timeout <= 0)
        return timeout;
    uint64_t spent = (now_ns(CLOCK_MONOTONIC) - start) / NS_PER_MS;
    return spent >= (uint64_t)timeout ? 0 : timeout - (int)spent;
}

static short to_poll(uint32_t events)
{
    short p = 0;
    if (events & EPOLLIN)
        p |= POLLIN;
    if (events & EPOLLPRI)
        p |= POLLPRI;
    if (events & EPOLLOUT)
        p |= POLLOUT;
    return p;
}

static uint32_t to_epoll(short revents, uint32_t wanted)
{
    uint32_t e = 0;
    if (revents & POLLIN)
        e |= EPOLLIN;
    if (revents & POLLPRI)
        e |= EPOLLPRI;
    if (revents & POLLOUT)
        e |= EPOLLOUT;
    if (revents & POLLERR)
        e |= EPOLLERR;
    if (revents & POLLHUP) /* a reader then reads end of file: tell it too */
        e |= EPOLLHUP | (wanted & EPOLLIN);
    return e & (wanted | EPOLLERR | EPOLLHUP);
}

/* A timerfd is one end of a stream socket pair. The other end is ours:
 * epoll_wait() writes 8 bytes (the value 1) into it when the timer is due. */
struct timer {
    int rfd;            /* the caller's end */
    int wfd;            /* ours */
    clockid_t clock;
    uint64_t due_ns;    /* 0: disarmed */
    uint64_t period_ns; /* 0: fires once */
};

static struct timer *timers;
static int n_timers;

static struct timer *find_timer(int fd)
{
    for (int i = 0; i < n_timers; i++)
        if (timers[i].rfd == fd)
            return &timers[i];
    return NULL;
}

static int readable_now(int fd)
{
    struct pollfd p = {.fd = fd, .events = POLLIN};
    return poll(&p, 1, 0) > 0 && (p.revents & POLLIN);
}

/* Writes an expiry into the socket of each timer that is due, and moves its
 * due time on. */
static void fire_due_timers(void)
{
    for (int i = 0; i < n_timers; i++) {
        struct timer *t = &timers[i];
        if (t->due_ns == 0)
            continue;
        uint64_t now = now_ns(t->clock);
        if (t->due_ns > now)
            continue;
        /* The last expiry not read yet keeps it readable: write only when
         * it has been read. */
        if (!readable_now(t->rfd)) {
            uint64_t one = 1;
            if (send(t->wfd, &one, sizeof one, MSG_NOSIGNAL) < 0 && errno == EPIPE) {
                t->due_ns = 0; /* the caller closed its end */
                continue;
            }
        }
        if (t->period_ns == 0)
            t->due_ns = 0;
        else /* the next due time on the timer's schedule, after now */
            t->due_ns += ((now - t->due_ns) / t->period_ns + 1) * t->period_ns;
    }
}

/* Milliseconds until the first armed timer in this instance's list is due
 * (rounded up, so never early), or -1 if there is none. */
static int ms_to_next_timer(const struct instance *in)
{
    int64_t best = -1;
    for (int i = 0; i < n_timers; i++) {
        const struct timer *t = &timers[i];
        if (t->due_ns == 0 || find_fd(in, t->rfd) < 0)
            continue;
        uint64_t now = now_ns(t->clock);
        int64_t ms = t->due_ns <= now ? 0 : (int64_t)((t->due_ns - now + NS_PER_MS - 1) / NS_PER_MS);
        if (best < 0 || ms < best)
            best = ms;
    }
    return best > INT_MAX ? INT_MAX : (int)best;
}

int timerfd_create(int clockid, int flags)
{
    if ((clockid != CLOCK_MONOTONIC && clockid != CLOCK_REALTIME)
        || (flags & ~(TFD_NONBLOCK | TFD_CLOEXEC))) {
        errno = EINVAL;
        return -1;
    }
    int p[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, p) < 0)
        return -1;
    fcntl(p[1], F_SETFL, fcntl(p[1], F_GETFL) | O_NONBLOCK); /* ours never blocks */
    fcntl(p[1], F_SETFD, FD_CLOEXEC);
    if (flags & TFD_NONBLOCK)
        fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
    if (flags & TFD_CLOEXEC)
        fcntl(p[0], F_SETFD, FD_CLOEXEC);

    /* A timer listed under this number was closed: start it afresh. */
    struct timer *t = find_timer(p[0]);
    if (t != NULL) {
        close(t->wfd);
    } else {
        struct timer *more = realloc(timers, (n_timers + 1) * sizeof *more);
        if (more == NULL) {
            close(p[0]);
            close(p[1]);
            errno = ENOMEM;
            return -1;
        }
        timers = more;
        t = &timers[n_timers++];
    }
    *t = (struct timer){.rfd = p[0], .wfd = p[1], .clock = clockid};
    return p[0];
}

static uint64_t to_ns(struct timespec ts)
{
    return (uint64_t)ts.tv_sec * NS_PER_SEC + (uint64_t)ts.tv_nsec;
}

static struct timespec to_timespec(uint64_t ns)
{
    struct timespec ts = {.tv_sec = (time_t)(ns / NS_PER_SEC), .tv_nsec = (long)(ns % NS_PER_SEC)};
    return ts;
}

int timerfd_settime(int fd, int flags, const struct itimerspec *new_value,
                    struct itimerspec *old_value)
{
    struct timer *t = find_timer(fd);
    if (t == NULL || (flags & ~TFD_TIMER_ABSTIME)) {
        errno = EINVAL;
        return -1;
    }
    if (new_value == NULL) {
        errno = EFAULT;
        return -1;
    }
    if (new_value->it_value.tv_sec < 0 || new_value->it_interval.tv_sec < 0
        || new_value->it_value.tv_nsec < 0 || new_value->it_value.tv_nsec >= (long)NS_PER_SEC
        || new_value->it_interval.tv_nsec < 0 || new_value->it_interval.tv_nsec >= (long)NS_PER_SEC) {
        errno = EINVAL;
        return -1;
    }

    uint64_t now = now_ns(t->clock);
    if (old_value != NULL) {
        old_value->it_value = to_timespec(t->due_ns == 0 ? 0 : t->due_ns > now ? t->due_ns - now : 1);
        old_value->it_interval = to_timespec(t->period_ns);
    }

    /* Setting the timer drops an expiry that has not been read. */
    uint64_t dropped;
    while (readable_now(t->rfd) && read(t->rfd, &dropped, sizeof dropped) > 0) {
    }

    uint64_t value = to_ns(new_value->it_value);
    t->period_ns = to_ns(new_value->it_interval);
    if (value == 0)
        t->due_ns = 0;
    else
        t->due_ns = flags & TFD_TIMER_ABSTIME ? value : now + value;
    return 0;
}

/* epoll_wait(): one poll() on the whole interest list. Level-triggered: a
 * descriptor that is still ready is reported again at the next call. */
int epoll_wait(int epfd, struct epoll_event *events, int maxevents, int timeout)
{
    struct instance *in = find_instance(epfd);
    if (in == NULL) {
        errno = fcntl(epfd, F_GETFD) < 0 ? EBADF : EINVAL; /* not open, or not an instance */
        return -1;
    }
    if (events == NULL || maxevents <= 0) {
        errno = EINVAL;
        return -1;
    }

    const uint64_t start = now_ns(CLOCK_MONOTONIC);
    for (;;) {
        fire_due_timers();
        int wait = time_left(start, timeout);
        int next = ms_to_next_timer(in);
        if (next >= 0 && (wait < 0 || next < wait))
            wait = next;

        int count = in->count;
        struct pollfd *p = calloc(count > 0 ? count : 1, sizeof *p);
        if (p == NULL) {
            errno = ENOMEM;
            return -1;
        }
        for (int i = 0; i < count; i++) {
            p[i].fd = in->list[i].fd;
            p[i].events = to_poll(in->list[i].events);
        }

        int r = poll(p, count, wait);
        if (r < 0) {
            int e = errno;
            free(p);
            errno = e;
            return -1; /* EINTR too: what a signal means is the caller's to decide */
        }

        /* At most maxevents, starting where the last call stopped, so that
         * every ready descriptor gets its turn. */
        int n = 0, last = -1;
        for (int k = 0; k < count && n < maxevents; k++) {
            int j = (in->next + k) % count;
            uint32_t e = to_epoll(p[j].revents, in->list[j].events);
            if (e == 0)
                continue;
            events[n].events = e;
            events[n].data = in->list[j].data;
            n++;
            last = j;
        }
        if (last >= 0)
            in->next = (last + 1) % count;

        /* A descriptor closed without EPOLL_CTL_DEL leaves the list. */
        for (int j = count - 1; j >= 0; j--)
            if (p[j].revents & POLLNVAL)
                in->list[j] = in->list[--in->count];
        free(p);

        if (n > 0)
            return n;
        if (time_left(start, timeout) == 0)
            return 0;
        /* Woken for a timer, or only closed descriptors were found: again. */
    }
}
