#!/usr/bin/ksh
# Copyright (c) 2015-2026 Contributors as noted in the AUTHORS file
#
# This file is part of Solo5, a sandboxed execution environment.
#
# Permission to use, copy, modify, and/or distribute this software
# for any purpose with or without fee is hereby granted, provided
# that the above copyright notice and this permission notice appear
# in all copies.
#
# THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL
# WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED
# WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE
# AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR
# CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS
# OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT,
# NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
# CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

# run-tests-aix.sh: The spt tests from tests.bats for the wpar tender. AIX has
# neither bash nor timeout(1), and the guests are built on another machine, so
# this needs only the tender and the directory with the *.spt files.
#
# Usage: run-tests-aix.sh TENDER DIR [ net ]
#
# With "net", run the network tests instead. They need root and these
# interfaces, see "Networking" in tenders/wpar/WPAR.md:
#
#   tap0 192.0.2.1/24, tap1 198.51.100.1/24

tender=$1
dir=$2
[ -x "$tender" ] && [ -d "$dir" ] || { echo "usage: $0 TENDER DIR [ net ]"; exit 2; }
tmp=/tmp/solo5-tests.$$
mkdir "$tmp" || exit 1
trap 'rm -rf "$tmp"' EXIT
img=$tmp/storage.img
passed=0 failed=0 known=0

# t NAME EXPECTED-STATUS EXPECTED-OUTPUT [ TENDER OPTIONS ] -- TEST [ ARGS ]
# KNOWN=reason marks a test that cannot pass on AIX.
t() {
    name=$1 want=$2 text=$3
    shift 3
    set -A opts -- --mem=2
    while [ "$1" != -- ]; do
        opts[${#opts[*]}]=$1
        shift
    done
    test=$2
    shift 2
    (ulimit -c 0; exec perl -e 'alarm 120; exec @ARGV' "$tender" "${opts[@]}" -- \
        "$dir/$test.spt" "$@") >"$tmp/out" 2>&1
    got=$?
    if [ "$got" = "$want" ] && grep -q -- "$text" "$tmp/out"; then
        echo "ok      $name"
        passed=$((passed + 1))
    elif [ -n "$KNOWN" ]; then
        echo "known   $name (status $got, not $want): $KNOWN"
        known=$((known + 1))
    else
        echo "FAILED  $name (status $got, not $want)"
        tail -15 "$tmp/out" | sed 's/^/        /'
        failed=$((failed + 1))
    fi
}

zeroes() {
    dd if=/dev/zero of="$1" bs="$2" count="$3" 2>/dev/null
}

summary() {
    echo "$passed passed, $failed failed, $known known AIX limitations"
    [ $failed -eq 0 ]
    exit
}

flood() {
    perl -e 'alarm 100; exec @ARGV' ping -f "$@"
}

if [ "$3" = net ]; then
    (sleep 1; flood -c 100000 192.0.2.2) >/dev/null 2>&1 &
    t net 0 SUCCESS --net:service0=tap0 -- test_net limit
    wait
    # One after the other: two flood pings at a time lose packets on AIX, even
    # when one of them is to 127.0.0.1, and the test waits for all of them.
    (sleep 1; flood -c 50000 192.0.2.2; flood -c 50000 198.51.100.2) \
        >/dev/null 2>&1 &
    t net_2if 0 SUCCESS --net:service0=tap0 --net:service1=tap1 -- \
        test_net_2if limit
    wait
    # Not 9000 as elsewhere: AIX does not allow more than 1500 for TAP.
    t net_mtu 0 "MTU is 1500" --net:service0=tap0 -- test_net_mtu
    (sleep 1; flood -c 10000 -p deadbeef 192.0.2.2) >/dev/null 2>&1 &
    t net_ring 0 SUCCESS --net:service0=tap0 -- test_net_ring
    wait
    summary
fi

t hello 0 SUCCESS -- test_hello Hello_Solo5
t quiet 0 SUCCESS -- test_quiet --solo5:quiet
grep -q Solo5: "$tmp/out" && { echo "FAILED  quiet: not quiet"; failed=$((failed + 1)); }
t output 0 '' -- test_output Output_Solo5
t globals 0 SUCCESS -- test_globals
t exception 139 '' -- test_exception
t zeropage 139 '' -- test_zeropage
t xnow 139 '' -- test_xnow
KNOWN="AIX does not enforce no-execute on mapped memory" \
    t wnox 139 '' -- test_wnox
t notls 139 '' -- test_notls
t tls 0 SUCCESS -- test_tls
t ssp 255 ABORT -- test_ssp
t fpu 0 SUCCESS -- test_fpu
t fpu_pe 0 SUCCESS -- test_fpu_pe
t time 0 SUCCESS -- test_time
# Numbers differ between systems and between 32 and 64-bit processes, so look
# them up in a tender that is running. SIGSYS is 12.
"$tender" --mem=2 -- "$dir/test_time.spt" >/dev/null 2>&1 &
pid=$!
sleep 1
kopen=$(perl -e 'open F, "/proc/$ARGV[0]/sysent" or die; binmode F; local $/;
    $x = <F>; for (0 .. unpack("x68N", $x) - 1) {
        ($n, $o) = unpack("x" . (72 + 32 * $_) . "NN", $x);
        print $n if unpack("x${o}Z*", $x) eq "kopen" }' $pid)
for i in 1 2 3 4 5; do
    t "seccomp $i" 140 "system call $kopen is not allowed" -- \
        test_seccomp "$kopen" "$tmp/escaped"
done
t "seccomp bogus" 132 '' -- test_seccomp 32767 "$tmp/escaped"
if [ -f "$tmp/escaped" ]; then
    echo "FAILED  seccomp: the guest created a file"
    failed=$((failed + 1))
fi
# Without its parent, the guest must not go on.
guests=$(ps -e -o ppid= -o pid= | awk -v p=$pid '$1 == p { print $2 }')
kill -9 $pid
sleep 1
if [ -z "$guests" ] || ps -p $guests >/dev/null; then
    echo "FAILED  orphan: guest '$guests' of $pid is still there"
    failed=$((failed + 1))
else
    echo "ok      orphan"
    passed=$((passed + 1))
fi
zeroes "$img" 4096 1024
t blk 0 SUCCESS --block:storage="$img" -- test_blk
zeroes "$img" 4096 1024
t "blk 4096" 0 SUCCESS --block:storage="$img" \
    --block-sector-size:storage=4096 -- test_blk
zeroes "$img" 2048 3
t "blk misaligned" 1 "must be block aligned" --block:storage="$img" \
    --block-sector-size:storage=4096 -- test_blk
zeroes "$img" 521 3
t "blk odd" 1 "Block size must be" --block:storage="$img" \
    --block-sector-size:storage=521 -- test_blk
zeroes "$img" 256 1
t "blk too small" 1 "Block size must be" --block:storage="$img" \
    --block-sector-size:storage=256 -- test_blk
set -A devs
i=0
while [ $i -lt 63 ]; do
    zeroes "$tmp/storage$i.img" 4096 1
    devs[$i]=--block:storage$i=$tmp/storage$i.img
    i=$((i + 1))
done
t mft_maxdevices 0 SUCCESS "${devs[@]}" -- test_mft_maxdevices

summary
