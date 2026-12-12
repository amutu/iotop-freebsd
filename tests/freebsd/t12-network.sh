#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# T12 - the io of a socket is network io and is not counted, while the io of
#       a regular file still is

. "$(dirname "$0")/common.sh"

cd "${IOTOP_DIR:-.}" || exit 1
need_root

IOTEST="${IOTEST:-./iotest}"
[ -x "$IOTEST" ] || { printf '  SKIP: %s is missing\n' "$IOTEST"; exit 77; }

# phase 1: the helper moves bytes over a socketpair without touching a file;
# no byte of that transfer may show up in the counters. The helper writes the
# few bytes of its report to a file, so allow for those.
GO="$TMPD/go"
rm -f "$GO"
"$IOTEST" n 20000000 3 3 "$GO" > "$TMPD/helper.out" 2>&1 &
HPID=$!
i=0
while [ ! -s "$TMPD/helper.out" ] && [ $i -lt 100 ]; do
	sleep 0.05
	i=$((i+1))
done

"$IOTOP" -b -n 10 -d 1 -p "$HPID" -a > "$TMPD/iotop.out" 2>&1 &
IPID=$!
sleep 1.5
: > "$GO"

wait $HPID
wait $IPID

WANT=$(awk '/^TOTAL/ { print $3 }' "$TMPD/helper.out")
nonzero "the helper moved bytes over the socket" "$WANT"

GOTR=$(sum_bytes "$TMPD/iotop.out" read)
GOTW=$(sum_bytes "$TMPD/iotop.out" write)
check "the socket reads are not counted (got $GOTR)" test "$GOTR" -lt 4096
check "the socket writes are not counted (got $GOTW)" test "$GOTW" -lt 4096

# phase 2: the positive control - the bytes of a regular file must still be
# counted, so that phase 1 can not pass with a dead backend
rm -f "$GO"
make_file "$TMPD/data.bin" 4
"$IOTEST" w "$TMPD/data.bin" 4000000 1 1 3 "$GO" > "$TMPD/helper2.out" 2>&1 &
HPID=$!
i=0
while [ ! -s "$TMPD/helper2.out" ] && [ $i -lt 100 ]; do
	sleep 0.05
	i=$((i+1))
done

"$IOTOP" -b -n 8 -d 1 -p "$HPID" -a > "$TMPD/iotop2.out" 2>&1 &
IPID=$!
sleep 1.5
: > "$GO"

wait $HPID
wait $IPID

WANT=$(awk '/^TOTAL/ { print $3 }' "$TMPD/helper2.out")
GOT=$(last_bytes "$TMPD/iotop2.out" "$HPID" write)

nonzero "the helper wrote bytes to the file" "$WANT"
nonzero "iotop reports the file writes of the helper" "$GOT"
if within "$GOT" "$WANT" 3; then
	pass "the write counter matches the file bytes ($GOT vs $WANT)"
else
	fail "the write counter matches the file bytes ($GOT vs $WANT)"
fi

rm -f "$TMPD/data.bin" "$TMPD/helper.out" "$TMPD/helper2.out" "$TMPD/iotop.out" "$TMPD/iotop2.out"
finish