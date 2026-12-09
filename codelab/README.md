# Files for the codelab "Port a Linux Event Loop to QNX: epoll and timerfd on poll()"

These are the files of a codelab written for
[qnx/codelabs](https://github.com/qnx/codelabs). It takes
`beat.c`, a small program written for Linux's epoll and timerfd, and builds
it for QNX 8.0 against a backend that provides those calls on `poll()`. The
reader downloads `beat.c`, `tests/` and `exercise.patch` from here, at the
commit the codelab names, and writes the rest from the codelab's pages.

| File | What it is |
|---|---|
| `beat.c` | the program: one UDP socket and one periodic timer in an epoll loop |
| `tests/check.h` | a very small test harness |
| `tests/test_ctl.c` | tests of `epoll_create1()` and `epoll_ctl()` (step 2) |
| `tests/test_wait.c` | tests of `epoll_wait()` (step 3) |
| `tests/test_timer.c` | tests of `timerfd_create()` and `timerfd_settime()` (step 4) |
| `platform/poll/sys/epoll.h`, `platform/poll/sys/timerfd.h` | the backend's headers (step 1) |
| `platform/poll/epoll_timerfd.c` | the backend as it is at the end of step 4 |
| `build.sh` | builds `beat` and the tests with `qcc` and copies them to the target |
| `exercise.patch` | the defect that the codelab's exercise plants in a copy of the backend |

This is a cut-down version of the backend in patch 0011
(`../patches/0011-platform-epoll-and-timerfd-on-poll.patch`).

The code here is © 2026 Anshul Bajaj, under the Apache License 2.0, as the
rest of this repository; each source file says so in its first lines.
