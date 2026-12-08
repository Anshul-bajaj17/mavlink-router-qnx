#!/bin/bash
# Routing scenario, host side. The router must already be running with one of
# tools/router*.conf.in: the FC endpoint (UDP server on 14540, or a UART),
# a UDP client to $GROUND_IP:14550 (ground A), a TCP client to
# $GROUND_IP:14560 with RetryTimeout = 1 (ground B), a TCP server on 5760.
#   scenario.sh <router-ip> <out-dir> [fc-link]
# fc-link is passed to fc_sim.py --to (default udp:<router-ip>:14540; for a
# VM serial port, unix:<socket>).
# Timeline (seconds): the FC starts at 0.5 (for 20 s), ground A on UDP the
# whole time, ground B accepts the router's TCP connection for 0-6 s, is gone
# 6-10 s, listens again 10-20 s (the router reconnects by itself), ground C
# connects to the router's TCP server 2-7 s and again 15-20 s. Every ground sends a
# HEARTBEAT back once a second, which the router forwards to the FC.
# Ground A also writes the arrival time of every FC frame (arrivals-A.txt).
set -u
R=$1; OUT=$2; FC=${3:-udp:$1:14540}; mkdir -p "$OUT"
D=$(cd "$(dirname "$0")" && pwd)
py() { python3 -I "$@"; }
py "$D/ground.py" --name A --sysid 250 --udp 0.0.0.0:14550 --seconds 21 --arrivals "$OUT/arrivals-A.txt" > "$OUT/ground-A.json" &
pa=$!
py "$D/ground.py" --name B1 --sysid 251 --tcp-listen 0.0.0.0:14560 --seconds 6 > "$OUT/ground-B1.json" &
pb1=$!
sleep 0.5
py "$D/fc_sim.py" --to "$FC" --rate 50 --seconds 20 > "$OUT/fc.json" &
pf=$!
sleep 1.5
py "$D/ground.py" --name C1 --sysid 252 --tcp "$R:5760" --seconds 5 > "$OUT/ground-C1.json" &
pc1=$!
wait $pb1
sleep 4
py "$D/ground.py" --name B2 --sysid 251 --tcp-listen 0.0.0.0:14560 --seconds 10 > "$OUT/ground-B2.json" &
pb2=$!
wait $pc1
sleep 5
py "$D/ground.py" --name C2 --sysid 252 --tcp "$R:5760" --seconds 5 > "$OUT/ground-C2.json" &
pc2=$!
wait $pf $pa $pb2 $pc2
cat "$OUT"/fc.json "$OUT"/ground-*.json
