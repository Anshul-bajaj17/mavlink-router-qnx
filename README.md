# mavlink-router for QNX

**Demo video:** <https://youtu.be/2EOsoxmIFdk>

[mavlink-router](https://github.com/mavlink-router/mavlink-router) routes
MAVLink between a flight controller and ground endpoints over serial ports,
UDP and TCP. This repository builds it for QNX SDP 8.0 (x86_64) with `qcc`:

- [`patches/`](patches): thirteen patches against upstream commit
  [`5e38c7a`](https://github.com/mavlink-router/mavlink-router/commit/5e38c7a32391a1ba75cde05c61825257ad617411);
- [`qnx/`](qnx): a Meson cross file and the small wrapper that lets Meson
  drive `qcc`;
- [`build.sh`](build.sh): one script that fetches upstream at that commit,
  applies the patches and builds the router and its test programs;
- [`tools/`](tools): a simulated flight controller and simulated ground
  endpoints;
- [`tools/live.py`](tools/live.py): the live demo in the video, as run in
  it: a simulated flight controller and three simulated grounds on one
  screen (the router's address in `ROUTER`, the flight controller's link in
  `FC`);
- [`tools/demo.conf`](tools/demo.conf): the router's configuration in the
  video, with the flight controller on the VM's serial port `/dev/ser2`;
- [`qnx-ports-recipe/`](qnx-ports-recipe): a copy of the recipe in
  [qnx-ports/build-files#364](https://github.com/qnx-ports/build-files/pull/364)
  at `f587d5a` (its steps expect it at `ports/mavlink-router` in a clone of
  build-files), with its GitHub workflow stored as the plain file
  `github/workflows/mavlink-router.yml`;
- [`vm/`](vm): the script that runs the tests and the routing scenarios on a
  QNX VM;
- [`runs/`](runs): what those runs printed.

Upstream is referenced by URL and fetched at build time; this repository
holds no copy of its source or history, only the patches.

The patches are offered upstream in
[mavlink-router/mavlink-router#510](https://github.com/mavlink-router/mavlink-router/pull/510),
and a recipe that builds mavlink-router for QNX with the QNX ports'
build files in
[qnx-ports/build-files#364](https://github.com/qnx-ports/build-files/pull/364).

## Results

From [`runs/20261208`](runs/20261208): this repository at `97ce037`, the
router and tests as `build.sh` builds them, on a VM made as described below.

| | |
|---|---|
| Router built for QNX x86_64 | `mavlink-routerd` |
| Test programs built for QNX | `mainloop_test`, `endpoints_test`, `eventloop_test` (the last added by patch 0013) |
| Tests run on QNX | each program three times |
| Passed / failed on QNX | `mainloop_test` 2 / 0, `endpoints_test` 28 / 0, `eventloop_test` 5 / 0, in each of the three runs; none skipped or disabled |
| Routing scenario, flight controller on UDP | every frame delivered, in order: ground A got all 1020 of the flight controller's frames, each with the sequence number after the previous one; grounds B and C, which disconnected and came back (the router reconnecting to B by itself, C connecting to the router again), got theirs with no gap while connected; the flight controller got every ground's heartbeat (20 from A, 14 from B, 8 from C) |
| The same, flight controller on the serial port, 115200 baud, no flow control | the same: every frame delivered, in order, no gap; B and C reconnected |
| The same, 57600 baud, hardware flow control | the same |
| Serial port given on the command line | ground A got 255 of 255 frames, in order, no gap |

On Linux, `./build.sh host` (`-Depoll=system` and `-Depoll=poll`, both with
`--werror`) builds the patched source, and the three test programs pass with
each backend, three runs each: [`runs/20261209-host`](runs/20261209-host),
from this repository at `194b189`.

## What the patches change, and why

The patches follow the layout upstream's maintainer asked for in review of
the FreeBSD port
([mavlink-router#484](https://github.com/mavlink-router/mavlink-router/pull/484)):
no per-system `#ifdef` in the common code. A system other
than Linux gets a folder `src/platform/<system>/` whose headers stand in for
the Linux ones the code includes, and a `missing.h` included in every file.
The platform layer changes nothing on Linux: there is no
`src/platform/linux/`, and the system's epoll and timerfd are used as before.

| Patch | What it does | Why |
|---|---|---|
| 0001 xtermios: set the special characters by name | `reset_uart()` sets each control character through its `V*` index instead of copying a 32-entry array over `c_cc` | the array's layout is Linux's; by name, the size and order of `c_cc` don't matter. Same bytes on Linux |
| 0002 endpoint: flush the UART with tcflush() | `flush_uart()`, with `tcflush(fd, TCIOFLUSH)`, replaces `ioctl(fd, TCFLSH, TCIOFLUSH)` | `tcflush()` is the POSIX call for it |
| 0003 endpoint: ask for low latency only where TIOCGSERIAL is defined | the serial low-latency request (`TIOCGSERIAL`, `TIOCSSERIAL`) moves into `set_low_latency()`, which makes it only where `TIOCGSERIAL` is defined | the requests come from the Linux headers; a build without them neither makes the request nor logs a warning about it. Same code on Linux |
| 0004 log: expand %m in the logger | the logger replaces `%m` with the text of `errno` before formatting | `%m` is a GNU extension to `printf`; this way every log message keeps its error text with any C library |
| 0005 mainloop: include the socket headers it uses | `<sys/socket.h>`, `<netinet/in.h>` | they were only included indirectly |
| 0006 mainloop: let IPv4 clients reach the TCP server whatever the default | the TCP server clears `IPV6_V6ONLY` on its IPv6 socket | so that IPv4 clients can connect whatever the system's default for new IPv6 sockets (on Linux, `net.ipv6.bindv6only`) |
| 0007 build: look for systemd only when building for Linux | with `systemdsystemunitdir=auto` (the default), systemd is looked for, and required, only when building for Linux; elsewhere no unit file is installed | the QNX build neither needs systemd nor installs a unit; a directory given explicitly still installs it |
| 0008 build: link librt and libsocket only where needed | `librt` only where the C library lacks the `aio_*` calls, `libsocket` where `socket()` is not in the C library | the build finds what to link by feature checks, not by system name |
| 0009 build: add a platform folder per system | `-I src/platform/<system>` and `-include src/platform/<system>/missing.h`, where they exist | the mechanism above, after kmod's `shared/missing.h` |
| 0010 platform: add QNX | `src/platform/qnx/`: `missing.h` and the headers `asm/termbits.h`, `asm/ioctls.h`, `linux/serial.h`, `endian.h` | they map the Linux names the code uses (`termios2`, `TCGETS2`, `CRTSCTS`, `program_invocation_short_name`, ...) onto the QNX headers. `linux/serial.h` is empty: the QNX build leaves `TIOCGSERIAL` undefined, so it does not ask the serial port for low latency. The table in `src/platform/README.md` lists each header |
| 0011 platform: epoll and timerfd on poll() | `src/platform/poll/`: `epoll_create1`, `epoll_ctl`, `epoll_wait`, `timerfd_create` and `timerfd_settime` on `poll()`, chosen with `-Depoll=auto\|system\|poll` | the main loop is written against epoll and timerfd; the QNX build uses this poll() backend. `auto` keeps the system's wherever `sys/epoll.h` and `sys/timerfd.h` exist, and `-Depoll=poll` builds and tests it on Linux too |
| 0012 mainloop: clear the exit request in init() | `Mainloop::init()` clears `should_exit` | a second loop in the same process (as in the tests) returned at once |
| 0013 tests: add event loop tests | `eventloop_test`: descriptors in the loop, one modified and one removed while it runs; timeouts in order and not early, periodic, disarmed, deleted; 150 descriptors at once; a signal without `SA_RESTART`; `SIGTERM` | they test the main loop itself, against whichever backend the build uses |

The poll() backend is level-triggered only: `EPOLLET`, `EPOLLONESHOT` and
`EPOLLEXCLUSIVE` are refused with `EINVAL`, which the router never asks for.
A timer is a socket pair that `epoll_wait()` writes to when the timer is due,
so a timer only fires while the loop waits in `epoll_wait()`, which is the
only way `src/mainloop.cpp` uses timers. `src/platform/README.md` (from patch
0011) has the details.

## Build

On Linux x86_64 (tested on Ubuntu 24.04), with QNX SDP 8.0 installed, and
Meson, Ninja, CMake and pkg-config on `PATH` (for example in a Python
virtual environment):

```bash
pip install meson ninja cmake pkgconf
```

```bash
source ~/qnx800/qnxsdp-env.sh
```

```bash
./build.sh
```

`build.sh` fetches mavlink-router at the pinned commit (with its MAVLink
submodule), applies `patches/*.patch` with `git am`, builds googletest 1.14.0
for QNX, and builds into `work/build-qnx-x86_64`. The router is
`work/build-qnx-x86_64/src/mavlink-routerd`; the test programs
`mainloop_test`, `endpoints_test` and `eventloop_test` are next to it.
`./build.sh --no-tests` builds the router alone, without googletest.

`./build.sh host` builds the same patched source for Linux twice, with
`-Depoll=system` and with `-Depoll=poll`, with `--werror`, and runs the tests
of each.

The patched source is an ordinary git tree, `work/mavlink-router`, with the
patches as commits on top of `5e38c7a`.

## Run on a QNX VM

The runs in [`runs/`](runs) were made on a QEMU VM made with `mkqnximage`
from QNX SDP 8.0. To make one:

```bash
mkdir -p ~/qnx-vm && cd ~/qnx-vm
```

```bash
mkqnximage --type=qemu --arch=x86_64 --ssh-ident=$HOME/.ssh/id_ed25519.pub --noprompt
```

Then, from this repository:

```bash
VM_DIR=~/qnx-vm vm/run-vm.sh mytag
```

`vm/run-vm.sh` boots the VM with a second serial port, whose host end is a
Unix socket, copies the router and the test programs over ssh, and runs, in
order:

- `tests`: each test program three times;
- `udp`: the routing scenario with the simulated flight controller on UDP;
- `uart`: the same scenario with the flight controller on the VM's second
  serial port, `/dev/ser2`: at 115200 baud without flow control, then at
  57600 baud with hardware flow control;
- `uart-cli`: the serial port given on the router's command line
  (`mavlink-routerd -e <ground>:14550 /dev/ser2:115200`).

It stops the VM at the end. What it and the tools print goes to
`runs/<tag>/`; the router's own log and ground A's frame arrival times are
written there as well, for local use, and are not part of this repository.
`vm/run-vm.sh` lists its settings (`VM_DIR`, `SSH_KEY`, `REPEAT`, ...).

### The routing scenario

[`tools/scenario.sh`](tools/scenario.sh), with the router configured by
[`tools/router.conf.in`](tools/router.conf.in) (or
[`router-uart.conf.in`](tools/router-uart.conf.in)), over about 21 seconds:

- the simulated flight controller ([`tools/fc_sim.py`](tools/fc_sim.py))
  starts half a second in and, for 20 s, sends a HEARTBEAT at 1 Hz and
  ATTITUDE at 50 Hz: 1020 frames;
- ground A listens on UDP the whole time;
- ground B is a TCP server the router connects to: up for 0-6 s, gone for
  6-10 s, up again for 10-20 s, and the router reconnects by itself;
- ground C connects to the router's TCP server for 2-7 s and again for
  15-20 s;
- every ground sends its own HEARTBEAT once a second, which the router
  forwards to the flight controller.

Each ground ([`tools/ground.py`](tools/ground.py)) counts the frames it gets
from the flight controller and the sequence numbers skipped between two of
them in a row: 0 when every frame carries the previous number plus one, so
that none was lost, none came out of order and none twice;
[`tools/summary.py`](tools/summary.py) puts each scenario on one line. Ground
A receiving every frame, with no gaps, while B and C come and go, is the
check that one ground disconnecting and reconnecting does not disturb the
others. The tools use the Python standard library only.

[`tools/host-scenario.sh`](tools/host-scenario.sh) runs the same scenario
against a router on the Linux host.

## Limits

- Only x86_64 has been run. The recipe also builds for aarch64le, but nothing
  has been run there.
- The serial port in these runs is the VM's emulated one, not a physical
  UART. The runs check that the router, configured for that port, moves
  every frame from the flight controller through it to the grounds and, in
  the two serial routing scenarios, every ground's heartbeat back; they say
  nothing about a real wire.

No result here is a statement about QNX's own software. What was measured is
this project's software, on QNX 8.0 under QEMU, on a Windows laptop under WSL
2; times from those runs say so, and they do not stand for hardware.

## Licence

Apache License 2.0 ([LICENSE](LICENSE)), like mavlink-router. The patches
are changes to mavlink-router and are offered to it under its licence.

## AI-assisted development

This project is developed with AI assistance: code and documentation are
written with Claude (Anthropic) through Claude Code, and the commits it
contributed to carry a `Co-Authored-By` line.
