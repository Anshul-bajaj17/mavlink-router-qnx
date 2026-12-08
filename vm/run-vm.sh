#!/bin/bash
# Runs the QNX test programs and the routing scenarios on a QEMU VM made with
# mkqnximage (see the README), and keeps what they print.
#
#   vm/run-vm.sh <tag> [step ...]      results in runs/<tag>/
#
# Steps (default: all, in this order):
#   tests        every test program in $BUILD/src (*_test), 3 runs each
#   udp          scenario with the simulated FC on UDP
#   uart         scenario with the simulated FC on the VM's second serial port
#                (115200 baud, no flow control), then again at 57600 baud with
#                hardware flow control
#   uart-cli     the serial endpoint given on the command line (/dev/ser2:115200)
#
# Settings (environment):
#   VM_DIR      the mkqnximage folder of the VM            (default ~/qnx-vm)
#   VM_LOCK     a file to hold with flock for the whole run (default: none)
#   VM_BACKUP   1: back up the VM's folder first (vm/vm_disk.py) and restore it
#               after the run, for a VM that other work shares (default: 0)
#   BUILD       the QNX build folder                       (default work/build-qnx-x86_64)
#   SSH_KEY     the key the image accepts for root          (default ~/.ssh/id_ed25519)
#   REPEAT      how many times to run the udp and uart scenarios (default 1)
#   EXTRA_LIBS  more libraries (host paths) to copy to /tmp/mq/lib, for programs
#               built against shared libraries the image does not have
# The second serial port: QEMU gets
#   -chardev socket,id=ser2,path=<run>/ser2.sock,server=on,wait=off -device isa-serial,chardev=ser2
# through $VM_DIR/local/qemu-options; the simulated FC connects to that socket.
set -u
unset CDPATH   # cd must not search elsewhere or print the folder
cd "$(dirname "$0")/.."
TAG=${1:?usage: vm/run-vm.sh <tag> [tests] [udp] [uart] [uart-cli]}; shift
STEPS=${*:-tests udp uart uart-cli}
VM_DIR=${VM_DIR:-$HOME/qnx-vm}
# the folder's real path, as vm/vm_disk.py and the QEMU process's working folder see it
d=$(cd -- "$VM_DIR" 2>/dev/null && pwd -P) || { echo "run-vm.sh: no VM folder $VM_DIR" >&2; exit 2; }
VM_DIR=$d
export VM_DIR   # for vm/vm_disk.py
VM_LOCK=${VM_LOCK:-}
VM_BACKUP=${VM_BACKUP:-0}
BUILD=${BUILD:-$PWD/work/build-qnx-x86_64}
SSH_KEY=${SSH_KEY:-$HOME/.ssh/id_ed25519}
REPEAT=${REPEAT:-1}
EXTRA_LIBS=${EXTRA_LIBS:-}
OUT=$PWD/runs/$TAG
mkdir -p "$OUT"
log() { echo "[$(date -u +%H:%M:%S)] $*" | tee -a "$OUT/run.txt"; }
has() { case " $STEPS " in *" $1 "*) return 0 ;; esac; return 1; }
[ -x "$BUILD/src/mavlink-routerd" ] || { log "STOP: no mavlink-routerd in ${BUILD#$PWD/}/src (run ./build.sh first)"; exit 7; }

if pgrep -a qemu-system; then log "STOP: a QEMU is running"; exit 2; fi
if [ -n "$VM_LOCK" ]; then
    exec 9<"$VM_LOCK" || { log "STOP: cannot open $VM_LOCK"; exit 2; }
    flock -n 9 || { log "STOP: $VM_LOCK is held"; exit 2; }
    log "lock held"
fi
if [ "$VM_BACKUP" = 1 ]; then
    if [ -d "$VM_DIR.mavlink-qnx-backup" ]; then
        # an earlier run's backup: use it only if it is intact and the VM folder still equals it
        python3 -I vm/vm_disk.py verify >/dev/null && python3 -I vm/vm_disk.py status >/dev/null || { log "STOP: existing backup unusable"; exit 3; }
        log "existing backup of the VM folder verified; the folder equals it"
    else
        python3 -I vm/vm_disk.py backup >/dev/null && python3 -I vm/vm_disk.py verify >/dev/null || { log "STOP: backup failed"; exit 3; }
        log "VM folder backed up"
    fi
fi
# the source the build folder was configured from
SRC=$(python3 -I -c 'import json, sys; print(json.load(open(sys.argv[1]))["directories"]["source"])' \
    "$BUILD/meson-info/meson-info.json" 2>/dev/null)
log "mavlink-router $(git -C "${SRC:-work/mavlink-router}" describe --always --dirty 2>/dev/null) (tree $(git -C "${SRC:-work/mavlink-router}" rev-parse --short HEAD^{tree} 2>/dev/null)), the source of ${BUILD#$PWD/}; this repository $(git describe --always --dirty 2>/dev/null); steps: $STEPS"

source ~/qnx800/qnxsdp-env.sh >/dev/null
SOCK=$OUT/ser2.sock
QOPT=$VM_DIR/local/qemu-options
if has uart || has uart-cli; then
    rm -f "$SOCK"
    # the VM's own QEMU options are put back after the run (finish). A run that
    # ended before finish leaves its marker in its runs/<tag> and its serial-port
    # line in $QOPT; neither may be saved as the VM's own options.
    if [ -e "$OUT/qemu-options.saved" ]; then
        log "STOP: runs/$TAG holds the VM's QEMU options from an unfinished run; first: mv runs/$TAG/qemu-options.saved $QOPT"
        exit 2
    elif [ -e "$OUT/qemu-options.none" ]; then
        log "STOP: runs/$TAG holds the marker of an unfinished run (the VM had no QEMU options); first: rm $QOPT runs/$TAG/qemu-options.none"
        exit 2
    fi
    if grep -qs -- 'id=ser2,path=.*/ser2\.sock' "$QOPT"; then
        r=$(grep -o 'path=[^,]*' "$QOPT"); r=${r#path=}; r=${r%/ser2.sock}; r=${r#$PWD/}
        log "STOP: $QOPT holds the serial-port line of an unfinished run, $r; first: mv $r/qemu-options.saved $QOPT, or, if $r has qemu-options.none instead, rm $QOPT $r/qemu-options.none"
        exit 2
    fi
    if [ -e "$QOPT" ]; then cp -p "$QOPT" "$OUT/qemu-options.saved"; else : > "$OUT/qemu-options.none"; fi
    echo "-chardev socket,id=ser2,path=$SOCK,server=on,wait=off -device isa-serial,chardev=ser2" > "$VM_DIR/local/qemu-options"
    log "second serial port: QEMU $(sed "s#$PWD/##" "$VM_DIR/local/qemu-options")"
fi
finish() {
    trap '' INT TERM HUP   # a second Ctrl-C or a closed terminal must not cut the clean-up short
    log "stopping the VM"
    (cd "$VM_DIR" && mkqnximage --stop >/dev/null 2>&1)
    for i in $(seq 1 20); do
        pids=$(for p in $(pgrep qemu-system); do [ "$(readlink /proc/$p/cwd)" = "$VM_DIR" ] && echo $p; done)
        [ -z "$pids" ] && break
        [ $i = 10 ] && kill $pids
        sleep 1
    done
    pgrep -a qemu-system && log "a QEMU is still running" || log "no QEMU running"
    if [ "$VM_BACKUP" = 1 ]; then
        python3 -I vm/vm_disk.py restore >/dev/null && python3 -I vm/vm_disk.py status >/dev/null \
            && log "VM folder restored from the backup" || log "VM folder NOT restored: see vm/vm_disk.py status"
    fi
    if [ -e "$OUT/qemu-options.saved" ]; then
        mv "$OUT/qemu-options.saved" "$QOPT"
    elif [ -e "$OUT/qemu-options.none" ]; then
        rm -f "$QOPT" "$OUT/qemu-options.none"
    fi
    rm -f "$SOCK"
    [ -n "$VM_LOCK" ] && log "lock released"
}
# from here on, any exit (an error, Ctrl-C) stops the VM and puts things back
trap finish EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 129' HUP

# what may outlive this script does not inherit the lock's descriptor (9): the
# VM, the router's ssh session and its log stamper, the scenarios, and the
# uart-cli flight controller and ground (9<&- on each). The commands it waits
# for keep the descriptor while they run. A new command that could outlive the
# script needs 9<&- too.
( cd "$VM_DIR" && exec script -q -f -c "mkqnximage --run --noprompt" "$OUT/console.txt" ) </dev/null >/dev/null 2>&1 9<&- &
SSH=(ssh -i "$SSH_KEY" -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile="$OUT/known_hosts" -o ConnectTimeout=5 -o LogLevel=ERROR)
SCP=(scp -q -i "$SSH_KEY" -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile="$OUT/known_hosts" -o LogLevel=ERROR)
IP=
for i in $(seq 1 80); do
    IP=$(cd "$VM_DIR" && mkqnximage --getip 2>/dev/null | tail -1)
    if [ -n "$IP" ] && "${SSH[@]}" root@"$IP" true 2>/dev/null; then break; fi
    IP=; sleep 3
done

if [ -z "$IP" ]; then log "STOP: the VM did not answer on ssh"; exit 4; fi
log "VM up at $IP"
t() { "${SSH[@]}" -n root@"$IP" "$@"; }
token="$(hostname):$$:$(date +%s)"
TLOCK=/tmp/mavlink-qnx.lock
# a lock left by a run of this script on this host whose process has ended
# (the VM stopped before its removal reached the disk, say) is stale
owner=$(t "cat $TLOCK/owner 2>/dev/null")
case $owner in
"$(hostname)":*)
    opid=$(echo "$owner" | cut -d: -f2)
    if ! kill -0 "$opid" 2>/dev/null; then
        t "rm -r $TLOCK" && log "removed a stale target lock left by an earlier run from this host"
    fi ;;
esac
t "mkdir $TLOCK 2>/dev/null && echo '$token' >$TLOCK/owner" \
    && log "target lock $TLOCK taken" || { log "STOP: target lock $TLOCK held by another run"; exit 5; }
t "mkdir -p /tmp/mq/lib"

# the programs, and from the SDP each library they need that is not in the
# image's library folders (the programs run with LD_LIBRARY_PATH=/tmp/mq/lib)
shopt -s nullglob
progs=("$BUILD"/src/mavlink-routerd "$BUILD"/src/*_test)
shopt -u nullglob
"${SCP[@]}" "${progs[@]}" root@"$IP":/tmp/mq/
for lib in libregex.so.1 libc++.so.2 libsocket.so.4 libm.so.3 libgcc_s.so.1; do
    # one test per directory: ls of several paths fails when any one is missing
    where=$(t "for d in /proc/boot /lib /usr/lib; do [ -e \$d/$lib ] && echo \$d/$lib; done" 2>/dev/null)
    if [ -z "$where" ]; then
        src=$(ls $QNX_TARGET/x86_64/lib/$lib $QNX_TARGET/x86_64/usr/lib/$lib 2>/dev/null | head -1)
        "${SCP[@]}" "$src" root@"$IP":/tmp/mq/lib/ && log "copied $lib from the SDP to /tmp/mq/lib"
    fi
done
for lib in $EXTRA_LIBS; do
    "${SCP[@]}" "$lib" root@"$IP":/tmp/mq/lib/ && log "copied $(basename "$lib") to /tmp/mq/lib"
done

if has tests; then
    for p in "${progs[@]}"; do
        n=$(basename "$p"); [ "$n" = mavlink-routerd ] && continue
        for k in 1 2 3; do
            t "cd /tmp/mq && LD_LIBRARY_PATH=/tmp/mq/lib ./$n; echo \"exit=\$?\"" > "$OUT/$n-$k.txt" 2>&1
            log "$n run $k: $(grep -E '^\[  PASSED  \]|^\[  FAILED  \]|^\[  SKIPPED \]|tests? ran' "$OUT/$n-$k.txt" | tr '\n' ' ') $(tail -1 "$OUT/$n-$k.txt")"
        done
    done
fi

GIP=$(ip -4 -br addr show virbr0 | awk '{print $3}' | cut -d/ -f1)

# start_router <name> <router args...>: the router runs in the foreground of an
# ssh session that stays open (in the background here) for its whole life; each
# line of its log is stamped with the time this host read it (tools/stamp.py).
# The router's log is for local use: .gitignore keeps it out of the repository.
start_router() {
    local name=$1; shift
    "${SSH[@]}" -n root@"$IP" "cd /tmp/mq && LD_LIBRARY_PATH=/tmp/mq/lib ./mavlink-routerd $*; echo exit=\$?" 2>&1 9<&- \
        | python3 -I -u tools/stamp.py > "$OUT/router-$name.log" 9<&- &
    RSSH=$!
    sleep 2
    log "router started for $name: mavlink-routerd $*"
}
stop_router() {
    local name=$1
    t "slay -s TERM mavlink-routerd" >/dev/null 2>&1
    for i in $(seq 1 15); do kill -0 $RSSH 2>/dev/null || break; sleep 1; done
    kill -0 $RSSH 2>/dev/null && { log "router ssh still open after SIGTERM: killing it"; pkill -f "mavlink-routerd" -P $$; kill $RSSH; }
    # the exit status, as the shell that ran the router printed it (only that
    # line of the router's log is read)
    st=$(grep -o 'exit=[0-9]*$' "$OUT/router-$name.log" | tail -1)
    if [ -n "$st" ]; then
        log "router $name stopped, exit status ${st#exit=}"
    else
        log "router $name stopped, no exit status recorded (its ssh session ended or was killed)"
    fi
}
scenario() {
    local name=$1 fc=$2
    tools/scenario.sh "$IP" "$OUT/scenario-$name" "$fc" > "$OUT/scenario-$name.txt" 2>&1 9<&-
    python3 -I tools/summary.py "$OUT/scenario-$name" | tee -a "$OUT/run.txt"
}

# suffix for the k-th of REPEAT runs: none when REPEAT is 1
rep_name() { [ "$REPEAT" = 1 ] && echo "$1" || echo "$1-r$2"; }

if has udp; then
    sed "s/@GROUND_IP@/$GIP/" tools/router.conf.in > "$OUT/router-udp.conf"
    "${SCP[@]}" "$OUT/router-udp.conf" root@"$IP":/tmp/mq/router-udp.conf
    for k in $(seq 1 "$REPEAT"); do
        name=$(rep_name udp $k)
        start_router $name -c /tmp/mq/router-udp.conf -v
        scenario $name "udp:$IP:14540"
        stop_router $name
    done
fi

if has uart || has uart-cli; then
    t "[ -e /dev/ser2 ]" || { log "STOP: no /dev/ser2 on the target"; exit 6; }
    log "the second serial port is /dev/ser2"
fi

if has uart; then
    for k in $(seq 1 "$REPEAT"); do
        for cfg in "115200 false" "57600 true"; do
            set -- $cfg
            conf=uart-$1-flow-$2
            name=$(rep_name $conf $k)
            sed -e "s/@GROUND_IP@/$GIP/" -e "s#@UART_DEVICE@#/dev/ser2#" -e "s/@UART_BAUD@/$1/" -e "s/@UART_FLOW@/$2/" \
                tools/router-uart.conf.in > "$OUT/router-$conf.conf"
            "${SCP[@]}" "$OUT/router-$conf.conf" root@"$IP":/tmp/mq/router-$conf.conf
            start_router $name -c /tmp/mq/router-$conf.conf -v
            scenario $name "unix:$SOCK"
            stop_router $name
        done
    done
fi

if has uart-cli; then
    start_router uart-cli -v -e "$GIP:14550" /dev/ser2:115200
    python3 -I tools/ground.py --name A --sysid 250 --udp 0.0.0.0:14550 --seconds 7 > "$OUT/uart-cli-ground-A.json" 9<&- &
    gp=$!
    sleep 0.5
    python3 -I tools/fc_sim.py --to "unix:$SOCK" --rate 50 --seconds 5 > "$OUT/uart-cli-fc.json" 9<&-
    wait $gp
    log "uart-cli: $(cat "$OUT/uart-cli-fc.json") $(cat "$OUT/uart-cli-ground-A.json")"
    stop_router uart-cli
fi


t "rm -r $TLOCK && sync" && log "target lock released"
