#!/bin/sh
# SPDX-FileCopyrightText: 2026 Anshul Bajaj
# SPDX-License-Identifier: Apache-2.0
#
# build.sh: builds beat and the three test programs with the poll() backend
# for QNX 8.0 on x86_64, into qnx/, and copies them to root's home on the
# target whose address is in $VM.
set -e
: "${VM:?set VM to the address of your QNX target first}"
mkdir -p qnx
flags="-Vgcc_ntox86_64 -Wall -Wextra -O2 -I platform/poll"
qcc $flags -o qnx/beat beat.c platform/poll/epoll_timerfd.c -l socket
for t in test_ctl test_wait test_timer; do
    qcc $flags -o qnx/$t tests/$t.c platform/poll/epoll_timerfd.c -l socket
done
echo "built: qnx/beat qnx/test_ctl qnx/test_wait qnx/test_timer"
# If the copy fails, try again for a few seconds before giving up.
for try in 1 2 3 4 5; do
    if scp -q qnx/beat qnx/test_ctl qnx/test_wait qnx/test_timer "root@$VM:" 2>/dev/null; then
        echo "copied to $VM"
        exit 0
    fi
    sleep 1
done
scp -q qnx/beat qnx/test_ctl qnx/test_wait qnx/test_timer "root@$VM:"
