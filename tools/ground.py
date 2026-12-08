#!/usr/bin/env python3
"""Simulated ground endpoint: receives MAVLink v2 from the router and counts
it, and sends its own HEARTBEAT back once a second (--sysid, default 255).

    ground.py --name A --udp 0.0.0.0:14550 --seconds 20          listen on UDP
    ground.py --name B --tcp-listen 0.0.0.0:14560 --seconds 20   accept the router's TCP connection
    ground.py --name C --tcp 192.168.122.50:5760 --seconds 5     connect to the router's TCP server

Prints one JSON line at the end: frames per sending system and message,
sequence gaps (per sending system, the sequence numbers skipped between two
frames received in a row, modulo 256: 0 when every frame carries the previous
number plus one; a sender that restarts its counter shows as a jump),
bad CRCs, heartbeats sent, and first/last receive times relative to start.
With --arrivals FILE, also writes one line per frame from the FC (sysid 1):
the time it was parsed (time.monotonic(), the system-wide monotonic clock),
its sequence number and message name.
"""
import argparse
import json
import os
import select
import socket
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mav  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", required=True)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--udp")
    g.add_argument("--tcp")
    g.add_argument("--tcp-listen")
    ap.add_argument("--seconds", type=float, default=20.0)
    ap.add_argument("--sysid", type=int, default=255)
    ap.add_argument("--no-heartbeat", action="store_true")
    ap.add_argument("--arrivals")
    a = ap.parse_args()

    t0 = time.monotonic()
    p = mav.Parser()
    arrivals = open(a.arrivals, "w") if a.arrivals else None
    counts, gaps, last_seq = {}, {}, {}
    first = last = None
    listener = None
    peer = None          # where to send heartbeats over UDP: the router's socket, once heard
    if a.udp:
        host, port = a.udp.rsplit(":", 1)
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind((host, int(port)))
    elif a.tcp:
        host, port = a.tcp.rsplit(":", 1)
        s = socket.create_connection((host, int(port)), timeout=5)
    else:
        host, port = a.tcp_listen.rsplit(":", 1)
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind((host, int(port)))
        listener.listen(1)
        s = None
    connected_at = None
    hb_seq, hb_sent = 0, 0
    next_hb = float("inf") if a.no_heartbeat else time.monotonic() + 1.0

    def heartbeat():
        nonlocal hb_seq, hb_sent
        # type 6 (GCS), autopilot 8 (invalid: not an autopilot), modes 0, state 4 (active), version 3
        frame = mav.pack(0, hb_seq, a.sysid, 190, 0, 6, 8, 0, 4, 3)
        try:
            if a.udp:
                if peer is None:
                    return
                s.sendto(frame, peer)
            else:
                s.sendall(frame)
        except OSError:
            return
        hb_seq += 1
        hb_sent += 1

    while True:
        now = time.monotonic()
        left = a.seconds - (now - t0)
        if left <= 0:
            break
        if s is None:
            r, _, _ = select.select([listener], [], [], left)
            if r:
                s, _ = listener.accept()
                connected_at = round(time.monotonic() - t0, 3)
            continue
        if now >= next_hb:
            heartbeat()
            next_hb += 1.0
        r, _, _ = select.select([s], [], [], min(left, max(0.0, next_hb - now)))
        if not r:
            continue
        if a.udp:
            data, peer = s.recvfrom(65536)
        else:
            data = s.recv(65536)
            if not data:
                break  # the router closed the connection
        for msgid, seq, sysid, compid, _payload in p.feed(data):
            now = round(time.monotonic() - t0, 3)
            first = first if first is not None else now
            last = now
            key = f"{sysid}:{mav.NAMES.get(msgid, msgid)}"
            counts[key] = counts.get(key, 0) + 1
            if sysid in last_seq:
                gaps[sysid] = gaps.get(sysid, 0) + ((seq - last_seq[sysid] - 1) & 0xFF)
            else:
                gaps.setdefault(sysid, 0)
            last_seq[sysid] = seq
            if arrivals is not None and sysid == 1:
                arrivals.write(f"{time.monotonic():.6f} {seq} {mav.NAMES.get(msgid, msgid)}\n")
    if s is not None:
        s.close()
    if listener is not None:
        listener.close()
    if arrivals is not None:
        arrivals.close()
    fc_frames = sum(v for k, v in counts.items() if k.startswith("1:"))
    print(json.dumps({"ground": a.name, "fc_frames": fc_frames, "fc_seq_gaps": gaps.get(1, 0),
                      "frames": counts, "seq_gaps": {str(k): v for k, v in gaps.items()},
                      "bad_crc": p.bad_crc, "unknown": p.unknown, "heartbeats_sent": hb_sent,
                      "first_s": first, "last_s": last, "connected_s": connected_at}))


if __name__ == "__main__":
    main()
