# Runs

[`20261208`](20261208) is one run of [`vm/run-vm.sh`](../vm/run-vm.sh) on
QNX 8.0 x86_64 under QEMU, on a Windows laptop under WSL 2: this repository
at `97ce037`; mavlink-router `5e38c7a` with [`patches/`](../patches) applied
by `build.sh`. The times in its files (test durations, the seconds in the
grounds' results) come from that setup and do not stand for hardware.

[`20261209-host`](20261209-host) is the build machine (Linux x86_64, under
WSL 2 on the same laptop): this repository at `194b189`, built by
`./build.sh host`, each test program run three times with each epoll and
timerfd: the system's (`system-<program>-<k>.txt`) and the poll() backend
(`poll-<program>-<k>.txt`). Its `run.txt` has one line per run.

Files of `20261208`:

| File | What it is |
|---|---|
| `run.txt` | the script's log, with one line per scenario from `tools/summary.py` |
| `<program>-<k>.txt` | what test program `<program>` printed in run `<k>` |
| `router-<scenario>.conf` | the router's configuration for that scenario |
| `scenario-<scenario>.txt` | what `tools/scenario.sh` printed |
| `scenario-<scenario>/fc.json` | the simulated flight controller: frames sent, heartbeats received back |
| `scenario-<scenario>/ground-*.json` | each ground: frames received per sender and message, sequence numbers skipped |
| `uart-cli-*.json` | the run with the serial port given on the router's command line |

In each `ground-A.json`, `seq_gaps` of 251 for sender 251 (ground B) and 252
for sender 252 (ground C) are not lost frames: B and C come back as new
processes whose heartbeat counters start again at 0, a jump of 251 or 252
modulo 256. Ground A got all 14 of B's and all 8 of C's heartbeats.

Not kept here: the VM's console, ssh's `known_hosts`, the router's own log
and ground A's frame arrival times (see `.gitignore`).
