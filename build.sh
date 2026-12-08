#!/bin/bash
# Builds mavlink-router for QNX SDP 8.0 from upstream's source at a pinned
# commit, with the patches in patches/ applied.
#
#   ./build.sh              QNX x86_64: the router and its test programs
#   ./build.sh --no-tests   QNX x86_64: the router alone (no googletest)
#   ./build.sh host         Linux: the patched source with each epoll backend
#                           (-Depoll=system and -Depoll=poll), tests run
#
# Needs git, curl, python3, meson, ninja, and for the tests cmake and
# pkg-config; for QNX, the SDP's environment (source qnxsdp-env.sh first).
# Everything is made under work/.
set -euo pipefail
cd "$(dirname "$0")"
ROOT=$PWD
UPSTREAM_URL=https://github.com/mavlink-router/mavlink-router.git
UPSTREAM_COMMIT=5e38c7a32391a1ba75cde05c61825257ad617411
GTEST_URL=https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz
GTEST_SHA256=8ad598c73ad796e0d8280b082cebd82a630d73e73cd3c70057938a6501bba5d7
W=$ROOT/work
SRC=$W/mavlink-router

mode=qnx
tests=yes
for a in "$@"; do
    case $a in
    host) mode=host ;;
    --no-tests) tests=no ;;
    -h | --help) sed -n '2,12p' "$0"; exit 0 ;;
    *) echo "build.sh: unknown argument $a" >&2; exit 2 ;;
    esac
done
need() { command -v "$1" >/dev/null || { echo "build.sh: $1 not found${2:+ ($2)}" >&2; exit 1; }; }
for c in git curl python3 meson ninja; do need $c; done
if [ $tests = yes ]; then need cmake; need pkg-config; fi
if [ $mode = qnx ]; then
    need qcc "source qnxsdp-env.sh from QNX SDP 8.0 first"
    need ntox86_64-ar "source qnxsdp-env.sh from QNX SDP 8.0 first"
fi
mkdir -p "$W"

# 1. Upstream at the pinned commit, with the patches applied; made again when
#    the patches change.
stamp=$W/.patched-$(cat patches/*.patch | sha256sum | cut -c1-16)
if [ ! -f "$stamp" ]; then
    echo "== mavlink-router $UPSTREAM_COMMIT from $UPSTREAM_URL"
    rm -rf "$SRC" "$W"/.patched-*
    git init -q "$SRC"
    git -C "$SRC" remote add origin "$UPSTREAM_URL"
    git -C "$SRC" fetch -q --depth 1 origin "$UPSTREAM_COMMIT"
    git -C "$SRC" checkout -q FETCH_HEAD
    git -C "$SRC" submodule update -q --init --depth 1 || git -C "$SRC" submodule update -q --init
    echo "== applying $(ls patches/*.patch | wc -l) patches"
    git -C "$SRC" -c user.name=build.sh -c user.email=build.sh@localhost am -q "$ROOT"/patches/*.patch
    touch "$stamp"
fi

# 2. googletest 1.14.0 (C++14, like mavlink-router),
#    installed under work/stage/<name>; Meson finds it through pkg-config.
gtest() {
    local name=$1; shift
    local stage=$W/stage/$name
    [ -f "$stage/lib/pkgconfig/gtest.pc" ] && return 0
    if [ ! -d "$W/googletest-1.14.0" ]; then
        echo "== googletest 1.14.0 from $GTEST_URL"
        curl -fsSL -o "$W/googletest-1.14.0.tar.gz" "$GTEST_URL"
        echo "$GTEST_SHA256  $W/googletest-1.14.0.tar.gz" | sha256sum -c --quiet -
        tar -xzf "$W/googletest-1.14.0.tar.gz" -C "$W"
    fi
    echo "== googletest for $name"
    rm -rf "$W/build-gtest-$name"
    # -fmacro-prefix-map: the test programs name gtest_main.cc relative to work/
    cmake -S "$W/googletest-1.14.0" -B "$W/build-gtest-$name" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_GMOCK=OFF -DCMAKE_INSTALL_PREFIX="$stage" -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_CXX_FLAGS="-fmacro-prefix-map=$W/=" "$@" \
        > "$W/build-gtest-$name.log" 2>&1
    ninja -C "$W/build-gtest-$name" install >> "$W/build-gtest-$name.log" 2>&1
}

TARGETS=()   # what ninja builds: everything, or (with --no-tests, for QNX) the router alone
setup() { # setup <build dir> <meson options...>
    local b=$1; shift
    # --wipe: Meson keeps what it found (googletest's link flags, say) across --reconfigure
    if [ -d "$b" ]; then meson setup --wipe "$b" "$SRC" "$@" > /dev/null; else meson setup "$b" "$SRC" "$@" > /dev/null; fi
    echo "== $(grep -m1 -o 'epoll and timerfd: [a-z]*' "$b/meson-logs/meson-log.txt" || true)"
    ninja -C "$b" "${TARGETS[@]}"
}

if [ $mode = qnx ]; then
    opts=(--cross-file "$ROOT/qnx/cross-qnx-x86_64.ini")
    if [ $tests = no ]; then TARGETS=(src/mavlink-routerd); fi
    if [ $tests = yes ]; then
        gtest qnx-x86_64 -DCMAKE_SYSTEM_NAME=QNX -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
            -DCMAKE_C_COMPILER=qcc -DCMAKE_C_COMPILER_TARGET=gcc_ntox86_64 \
            -DCMAKE_CXX_COMPILER=q++ -DCMAKE_CXX_COMPILER_TARGET=gcc_ntox86_64_cxx \
            -DCMAKE_AR="$(command -v ntox86_64-ar)"
        # googletest's regular expressions use regcomp(): link libregex with it
        sed -i 's/^\(Libs: .*-lgtest\) *$/\1 -lregex/' "$W/stage/qnx-x86_64/lib/pkgconfig/gtest.pc"
        opts+=(-Dpkg_config_path="$W/stage/qnx-x86_64/lib/pkgconfig")
    fi
    setup "$W/build-qnx-x86_64" "${opts[@]}"
    echo "== built for QNX x86_64 in work/build-qnx-x86_64/src:"
    (
        cd "$W/build-qnx-x86_64/src" && ls mavlink-routerd
        if [ $tests = yes ]; then
            ls *_test 2>/dev/null || { echo "build.sh: no test programs were built (Meson did not find googletest)" >&2; exit 1; }
        fi
    )
else
    opts=(--werror -Dsystemdsystemunitdir=)
    if [ $tests = yes ]; then
        gtest host
        opts+=(-Dpkg_config_path="$W/stage/host/lib/pkgconfig")
    fi
    for backend in system poll; do
        setup "$W/build-host-$backend" "${opts[@]}" -Depoll=$backend
        if [ $tests = yes ]; then meson test -C "$W/build-host-$backend" --print-errorlogs; fi
    done
fi
