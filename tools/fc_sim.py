#!/usr/bin/env python3
"""Simulated flight controller.

Sends MAVLink v2 HEARTBEAT (1 Hz) and ATTITUDE (--rate Hz) to the router for
--seconds seconds, and counts the frames that come back from the router
(the ground endpoints' heartbeats).

    fc_sim.py --to udp:192.168.122.50:14540          UDP to the router
    fc_sim.py --to unix:/path/to/serial.sock         a stream socket, e.g. the
                                                     host end of a VM's serial port

Prints one JSON line at the end.
"""
import argparse
import json
import math
import os
import select
import socket
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mav  # noqa: E402


def open_link(spec):
    kind, _, rest = spec.partition(":")
    if kind == "udp":
        host, port = rest.rsplit(":", 1)
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect((host, int(port)))
        return s
    if kind == "unix":
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.connect(rest)
        return s
    raise SystemExit(f"unknown link {spec!r}: use udp:HOST:PORT or unix:PATH")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--to", required=True)
    ap.add_argument("--rate", type=float, default=50.0)
    ap.add_argument("--seconds", type=float, default=20.0)
    ap.add_argument("--sysid", type=int, default=1)
    a = ap.parse_args()
    s = open_link(a.to)
    s.setblocking(False)
    parser = mav.Parser()
    received = {}
    seq = 0
    sent = {"HEARTBEAT": 0, "ATTITUDE": 0}
    t0 = time.monotonic()
    next_hb = t0
    period = 1.0 / a.rate
    k = 0

    def send(frame):
        view = memoryview(frame)
        while view:
            try:
                n = s.send(view)
                view = view[n:]
            except BlockingIOError:
                select.select([], [s], [], 1.0)

    def drain(wait):
        r, _, _ = select.select([s], [], [], max(0.0, wait))
        while r:
            try:
                data = s.recv(65536)
            except BlockingIOError:
                break
            if not data:
                break
            for msgid, _seq, sysid, _compid, _payload in parser.feed(data):
                key = f"{sysid}:{mav.NAMES.get(msgid, msgid)}"
                received[key] = received.get(key, 0) + 1
            r, _, _ = select.select([s], [], [], 0)

    while True:
        now = time.monotonic()
        if now - t0 >= a.seconds:
            break
        if now >= next_hb:
            # type 2 (quadrotor), autopilot 0 (generic), base_mode 0x81, state 4 (active), version 3
            send(mav.pack(0, seq, a.sysid, 1, 0, 2, 0, 0x81, 4, 3))
            seq += 1
            sent["HEARTBEAT"] += 1
            next_hb += 1.0
        t = now - t0
        send(mav.pack(30, seq, a.sysid, 1, int(t * 1000), 0.2 * math.sin(t), 0.1 * math.cos(t), t % 6.28,
                      0.0, 0.0, 0.0))
        seq += 1
        sent["ATTITUDE"] += 1
        k += 1
        drain(t0 + k * period - time.monotonic())
    drain(0.5)
    s.close()
    print(json.dumps({"fc_sim": {"link": a.to.split(":")[0], "sent": sent, "frames": seq,
                                 "received": received, "bad_crc": parser.bad_crc}}))


if __name__ == "__main__":
    main()
