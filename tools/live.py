#!/usr/bin/env python3
"""live.py: the live demo of mavlink-router on a QNX target, on one screen.

Runs a simulated flight controller and three simulated ground stations on this machine, and shows, as they happen,
the frames sent and the frames each ground got through the router:
  the flight controller sends HEARTBEAT and ATTITUDE (50 a second) into the link FC (unix:<socket>, the host end of
      the VM's serial port, or udp:<router>:14540), and counts the heartbeats that come back;
  ground A listens on UDP 14550 the whole time;
  ground B listens on TCP 14560, where the router connects to it; it closes at B_GONE and listens again at B_BACK;
  ground C connects to the router's own TCP port, 5760.
Every number on the screen is counted from frames whose checksum was verified (mav.py). A ground's gaps are sequence
numbers skipped between two frames of one connection.

Settings, from the environment: ROUTER (the target's address), FC (the link), LIVE_OUT (where the JSON goes).
"""
import json, os, select, socket, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'tools'))
import mav

RATE, LENGTH, B_GONE, B_BACK, DRAW = 50.0, 16.0, 5.0, 9.0, 0.2
ROUTER, FC = os.environ['ROUTER'], os.environ['FC']
RED, GREEN, BOLD, OFF = '\033[91m', '\033[92m', '\033[1m', '\033[0m'


class Ground:
    def __init__(self, name, how, sysid):
        self.name, self.how, self.sysid = name, how, sysid
        self.sock = self.listener = self.peer = None
        self.got = self.gaps = self.hb = self.links = 0
        self.seq = None; self.parser = mav.Parser(); self.bad = 0; self.state = 'waiting'

    def linked(self, sock, state):
        self.sock, self.state, self.seq = sock, state, None          # gaps are counted within one connection
        self.bad += self.parser.bad_crc; self.parser = mav.Parser(); self.links += 1

    def listen(self):
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind(('0.0.0.0', 14560)); s.listen(1); self.listener = s

    def drop(self):
        for s in (self.sock, self.listener):
            if s: s.close()
        self.sock = self.listener = None; self.state = 'gone'

    def read(self):
        if self.how == 'UDP': data, self.peer = self.sock.recvfrom(65536)
        else: data = self.sock.recv(65536)
        if not data: self.drop(); return
        for msgid, seq, sysid, _c, _p in self.parser.feed(data):
            if sysid != 1: continue
            self.got += 1
            if self.seq is not None: self.gaps += (seq - self.seq - 1) & 0xFF
            self.seq = seq

    def heartbeat(self):
        f = mav.pack(0, self.hb & 0xFF, self.sysid, 190, 0, 6, 8, 0, 4, 3)
        try:
            if self.how == 'UDP':
                if not self.peer: return
                self.sock.sendto(f, self.peer)
            elif self.sock: self.sock.sendall(f)
            else: return
        except OSError: return
        self.hb += 1


def main():
    a, b, c = Ground('A', 'UDP', 250), Ground('B', 'TCP', 251), Ground('C', 'TCP', 252)
    grounds = [a, b, c]
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    u.bind(('0.0.0.0', 14550)); a.linked(u, 'connected')
    b.listen()
    kind, _, rest = FC.partition(':')
    if kind == 'unix': fc = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); fc.connect(rest); link = "the VM's serial port"
    else:
        fc = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); h, p = rest.rsplit(':', 1); fc.connect((h, int(p))); link = 'UDP'
    sent = heard = k = 0; fcp = mav.Parser()
    by = {}

    def draw(first=False, final=False):
        L = [f'simulated flight controller, on {link}:',
             f'  {BOLD}sent {sent:4d} frames{OFF}   heard {heard:2d} heartbeats back', '']
        for g in grounds:
            st = {'connected': GREEN + 'connected', 'back': GREEN + 'back', 'gone': RED + 'gone', 'waiting': 'waiting'}[g.state] + OFF
            if final and g.got == sent and not g.gaps: st = GREEN + 'every frame' + OFF
            L.append(f'ground {g.name}, {g.how}  got {BOLD}{g.got:4d}{OFF} frames, {g.gaps} gaps  {st}')
        sys.stdout.write(('' if first else f'\033[{len(L)}A') + ''.join('\r\033[K' + l + '\n' for l in L)); sys.stdout.flush()

    def step(wait):
        """One wait for anything to read, then read it."""
        nonlocal heard
        socks = {g.sock: g for g in grounds if g.sock}
        lis = [b.listener] if b.listener and not b.sock else []
        r, _, _ = select.select(list(socks) + lis + [fc], [], [], max(0.0, wait))
        for s in r:
            if s is fc:
                for _m, _s, sysid, _c, _p in fcp.feed(fc.recv(65536)): heard += 1; by[sysid] = by.get(sysid, 0) + 1
            elif s in lis: n, _ = s.accept(); b.linked(n, 'back' if b.links else 'connected')
            else:
                try: socks[s].read()
                except OSError: socks[s].drop()

    def send(frame):
        v = memoryview(frame)
        while v: v = v[fc.send(v):]

    sys.stdout.write('\033[?25l'); draw(first=True)
    try:
        # the router's own TCP port for ground C; the router reaches ground B by itself
        c.linked(socket.create_connection((ROUTER, 5760), timeout=5), 'connected')
        t = time.monotonic()
        while not b.sock and time.monotonic() - t < 5: step(0.05); draw()
        if not b.sock: raise SystemExit('the router did not connect to ground B')
        t0 = time.monotonic(); nhb = t0; ghb = t0 + 1.0; nd = t0; down = up = False
        while True:
            now = time.monotonic(); t = now - t0
            if t >= LENGTH: break
            if now >= nhb: send(mav.pack(0, sent & 0xFF, 1, 1, 0, 2, 0, 0x81, 4, 3)); sent += 1; nhb += 1.0
            if now >= t0 + k / RATE:
                send(mav.pack(30, sent & 0xFF, 1, 1, int(t * 1000), 0.1, 0.1, t % 6.28, 0.0, 0.0, 0.0)); sent += 1; k += 1
            if now >= ghb:
                for g in grounds: g.heartbeat()
                ghb += 1.0
            if t >= B_GONE and not down: b.drop(); down = True
            if t >= B_BACK and not up: b.listen(); up = True
            if now >= nd: draw(); nd += DRAW
            step(min(t0 + k / RATE, nd) - time.monotonic())
        end = time.monotonic() + 1.5                       # what is still on its way
        while time.monotonic() < end and not (a.got == sent and c.got == sent): step(0.05); draw()
        step(0.1)
        draw(final=True)
    finally:
        sys.stdout.write('\033[?25h'); sys.stdout.flush()
    if os.environ.get('LIVE_OUT'):
        json.dump({'link': link, 'sent': sent, 'heard': heard, 'heard_by': by, 'fc_bad_crc': fcp.bad_crc,
                   'grounds': {g.name: {'got': g.got, 'gaps': g.gaps, 'links': g.links, 'heartbeats': g.hb, 'bad_crc': g.bad + g.parser.bad_crc} for g in grounds}},
                  open(os.environ['LIVE_OUT'], 'w'))


if __name__ == '__main__':
    main()
