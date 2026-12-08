#!/bin/bash
# Runs the routing scenario against a router on this Linux host.
#   host-scenario.sh <path to mavlink-routerd> <out-dir>
set -u
R=$1; OUT=$2; mkdir -p "$OUT"
D=$(cd "$(dirname "$0")" && pwd)
sed 's/@GROUND_IP@/127.0.0.1/' "$D/router.conf.in" > "$OUT/router.conf"
# the router's log, each line stamped with the time it was read (tools/stamp.py)
"$R" -c "$OUT/router.conf" -v > >(python3 -I -u "$D/stamp.py" > "$OUT/router.log") 2>&1 &
rp=$!
sleep 0.5
"$D/scenario.sh" 127.0.0.1 "$OUT/scenario" > "$OUT/scenario.txt" 2>&1
kill -TERM $rp; wait $rp; echo "router exit=$?" >> "$OUT/router.log"
cat "$OUT/scenario.txt"; tail -1 "$OUT/router.log"
grep -c -E 'Opened TCP Client|reconnect|Connection closed|New client' "$OUT/router.log"
grep -E 'TCP|reconnect|closed' "$OUT/router.log" | head -20
