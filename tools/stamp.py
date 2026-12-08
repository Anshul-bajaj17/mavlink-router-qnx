#!/usr/bin/env python3
"""Copies stdin to stdout, each line prefixed with the time it was read, from
the system-wide monotonic clock (time.monotonic(), to the microsecond), so
that it compares with ground.py --arrivals and is not moved by clock steps."""
import sys
import time

for line in sys.stdin:
    sys.stdout.write(f"{time.monotonic():.6f} {line}")
    sys.stdout.flush()
