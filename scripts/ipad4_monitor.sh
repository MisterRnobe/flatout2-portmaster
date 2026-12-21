#!/bin/sh
# Run over SSH with sh -s -- /path/to/session.log [sample_count].
set -eu
log=$1
pid=${log%/*}
pid=${pid##*-}
case "$pid" in ''|*[!0-9]*) exit 2;; esac
test -r "$log"
left=${2:-90}
while test "$left" -gt 0 && ps -p "$pid" -o comm= | grep -q '^/Applications/FO2GLES.app/FlatOut2$'; do
    date +%s
    for marker in 'SCENARIO.*ready' 'Guest frame=' 'FO2 MEMORY'; do
        grep "$marker" "$log" | tail -1
    done
    ioreg -r -n sgx -l -w0 2>/dev/null | grep '"PerformanceStatistics" =' || exit 1
    left=$((left - 1))
    sleep 1
done
